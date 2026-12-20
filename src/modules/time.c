/* Built-in module `time`. Clocks, sleep, local/UTC broken-down
 * time (TimeParts records), format/parse with our own directive subset (Windows has no
 * strptime), and the Stopwatch handle. UTC arithmetic is days-from-civil, not gmtime. */
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "buf.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "table.h"
#include "ustr.h"
#include "fuzz_sandbox.h"

/* The fuzz build reads fixed clocks (wall and monotonic), so two runs of one program print the same times (the differential target). */
#ifdef NYA_FUZZ
#define nya_now() 1700000000.0
#define nya_monotonic() 1000.0
#else
#define nya_now() plat_now()
#define nya_monotonic() plat_monotonic()
#endif

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* ---- calendar arithmetic ---- */

typedef struct TimeInfo {
    int year, month, day, hour, minute, second, weekday, yearday;
} TimeInfo;

#define UTC_MIN (-62135596800LL) /* 0001-01-01 00:00:00 */
#define UTC_MAX 253402300799LL   /* 9999-12-31 23:59:59 */

static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

static int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    int64_t era = floor_div(y, 400);
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int *y, int *m, int *d) {
    z += 719468;
    int64_t era = floor_div(z, 146097);
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yy + (*m <= 2));
}

static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static int days_in_month(int y, int m) {
    static const int dm[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && is_leap(y) ? 29 : dm[m - 1];
}

/* t must be in [UTC_MIN, UTC_MAX]. */
static void utc_parts(int64_t t, TimeInfo *ti) {
    int64_t days = floor_div(t, 86400);
    int64_t rem = t - days * 86400;
    civil_from_days(days, &ti->year, &ti->month, &ti->day);
    ti->hour = (int)(rem / 3600);
    ti->minute = (int)(rem % 3600 / 60);
    ti->second = (int)(rem % 60);
    int64_t wd = (days + 3) % 7; /* 1970-01-01 was a Thursday (3, Monday = 0) */
    ti->weekday = (int)(wd < 0 ? wd + 7 : wd);
    ti->yearday = (int)(days - days_from_civil(ti->year, 1, 1)) + 1;
}

static const char *const DAY_NAMES[7] = {"Monday", "Tuesday", "Wednesday", "Thursday",
                                         "Friday", "Saturday", "Sunday"};
static const char *const MONTH_NAMES[12] = {"January", "February", "March",     "April",
                                            "May",     "June",     "July",      "August",
                                            "September", "October", "November", "December"};

/* ---- timestamps and parts ---- */

/* The text of v for error messages (a NUL-terminated malloc'd copy is not needed: Buf). */
static bool repr_text(Interp *I, Value v, Buf *b) {
    buf_init(b);
    if (!value_repr(I, v, b)) {
        buf_free(b);
        return false;
    }
    buf_append(b, "", 1);
    return true;
}

/* Timestamp text for the message: a float's exponent is written 1e20, not 1e+20. */
static bool out_of_range(Interp *I, Value v, bool utc) {
    Buf b;
    if (!repr_text(I, v, &b)) return false;
    char *e = IS_FLOAT(v) ? strstr(b.data, "e+") : NULL;
    if (e) memmove(e + 1, e + 2, strlen(e + 2) + 1);
    nya_raise(I, ERR_VALUE, "Timestamp %s is out of range for %s time.", b.data,
              utc ? "UTC" : "local");
    buf_free(&b);
    return false;
}

/* Turns the optional timestamp argument (UNDEF/void = now) into whole seconds and broken-down
 * time. The fractional part is floored. */
static bool resolve_time(Interp *I, const char *fq, const char *pname, Value tv, bool utc,
                         int64_t *secs, TimeInfo *ti) {
    int64_t t;
    if (IS_UNDEF(tv) || IS_VOID(tv)) {
        t = (int64_t)floor(nya_now());
    } else if (IS_INT(tv)) {
        t = tv.as.i;
    } else {
        double d;
        if (!arg_num(I, fq, pname, tv, &d)) return false;
        d = floor(d);
        if (!isfinite(d) || d < -9e15 || d > 9e15) return out_of_range(I, tv, utc);
        t = (int64_t)d;
    }
    if (utc) {
        if (t < UTC_MIN || t > UTC_MAX) return out_of_range(I, tv, true);
        utc_parts(t, ti);
    } else {
        struct tm tmv;
        if (t < 0 || !plat_local_parts(t, &tmv)) return out_of_range(I, tv, false);
        ti->year = tmv.tm_year + 1900;
        ti->month = tmv.tm_mon + 1;
        ti->day = tmv.tm_mday;
        ti->hour = tmv.tm_hour;
        ti->minute = tmv.tm_min;
        ti->second = tmv.tm_sec > 59 ? 59 : tmv.tm_sec;
        ti->weekday = (tmv.tm_wday + 6) % 7;
        ti->yearday = tmv.tm_yday + 1;
    }
    *secs = t;
    return true;
}

static bool make_parts(Interp *I, const TimeInfo *ti, Value *out) {
    ObjClan *c = native_clan_get(I, "time.TimeParts");
    NYA_ASSERT(c);
    Value vals[8] = {V_INT(ti->year),   V_INT(ti->month),   V_INT(ti->day),
                     V_INT(ti->hour),   V_INT(ti->minute),  V_INT(ti->second),
                     V_INT(ti->weekday), V_INT(ti->yearday)};
    return record_new(I, c, vals, out);
}

FN(t_local) {
    BIND("time.local", 0, "t");
    int64_t secs;
    TimeInfo ti;
    if (!resolve_time(I, "time.local", "t", a[0], false, &secs, &ti)) return false;
    return make_parts(I, &ti, out);
}

FN(t_utc) {
    BIND("time.utc", 0, "t");
    int64_t secs;
    TimeInfo ti;
    if (!resolve_time(I, "time.utc", "t", a[0], true, &secs, &ti)) return false;
    return make_parts(I, &ti, out);
}

/* ---- clocks ---- */

FN(t_now) {
    BIND0("time.now");
    *out = V_FLOAT(nya_now());
    return true;
}

FN(t_now_ms) {
    BIND0("time.now_ms");
    *out = V_INT((int64_t)floor(nya_now() * 1000.0));
    return true;
}

FN(t_monotonic) {
    BIND0("time.monotonic");
    *out = V_FLOAT(nya_monotonic());
    return true;
}

FN(t_perf_counter) {
    BIND0("time.perf_counter");
    *out = V_FLOAT(nya_monotonic());
    return true;
}

FN(t_sleep) {
    FUZZ_REFUSE(I, "time.sleep()");
    BIND("time.sleep", 1, "seconds");
    double s;
    if (!arg_num(I, "time.sleep", "seconds", a[0], &s)) return false;
    if (isnan(s) || isinf(s)) return nya_raise(I, ERR_VALUE, "time.sleep() needs a finite number of seconds.");
    if (!(s >= 0)) {
        Buf b;
        if (!repr_text(I, a[0], &b)) return false;
        nya_raise(I, ERR_VALUE, "time.sleep() needs a number >= 0, got %s.", b.data);
        buf_free(&b);
        return false;
    }
    plat_sleep_interruptible(s);
    if (!NYA_POLL_INTERRUPT(I)) return false; /* Ctrl+C woke it early (REPL only) */
    *out = V_VOID;
    return true;
}

FN(t_elapsed) {
    BIND("time.elapsed", 1, "start");
    double s;
    if (!arg_num(I, "time.elapsed", "start", a[0], &s)) return false;
    *out = V_FLOAT(nya_now() - s);
    return true;
}

/* ---- format / parse ---- */

static bool unknown_code(Interp *I, const char *p, size_t left) {
    size_t n = 1;
    while (n < left && ((unsigned char)p[n] & 0xC0) == 0x80) n++;
    char code[8] = "";
    if (left > 0) memcpy(code, p, n > 4 ? 4 : n);
    return nya_raise(I, ERR_VALUE, "Unknown time format code '%%%s'.", code);
}

/* Every directive in fmt must be one we know (same set for format and parse). */
static bool check_format(Interp *I, ObjStr *fmt) {
    const char *p = fmt->chars;
    for (size_t i = 0; i < fmt->len; i++) {
        if (p[i] != '%') continue;
        i++;
        if (i >= fmt->len) return unknown_code(I, "", 0);
        if (!strchr("YmdHMSyjaAbBpI%", p[i]) || p[i] == '\0') return unknown_code(I, p + i, fmt->len - i);
    }
    return true;
}

static void put_num(Buf *b, int v, int width) { buf_appendf(b, "%0*d", width, v); }

FN(t_format) {
    BIND("time.format", 1, "fmt", "t", "utc");
    ObjStr *fmt;
    bool utc = false;
    if (!arg_str(I, "time.format", "fmt", a[0], &fmt)) return false;
    if (!IS_UNDEF(a[2]) && !arg_bool(I, "time.format", "utc", a[2], &utc)) return false;
    if (!check_format(I, fmt)) return false;
    int64_t secs;
    TimeInfo ti;
    if (!resolve_time(I, "time.format", "t", a[1], utc, &secs, &ti)) return false;
    Buf b;
    buf_init(&b);
    for (size_t i = 0; i < fmt->len; i++) {
        char ch = fmt->chars[i];
        if (ch != '%') {
            buf_append(&b, &fmt->chars[i], 1);
            continue;
        }
        switch (fmt->chars[++i]) {
        case 'Y': put_num(&b, ti.year, 4); break;
        case 'y': put_num(&b, ti.year % 100, 2); break;
        case 'm': put_num(&b, ti.month, 2); break;
        case 'd': put_num(&b, ti.day, 2); break;
        case 'H': put_num(&b, ti.hour, 2); break;
        case 'M': put_num(&b, ti.minute, 2); break;
        case 'S': put_num(&b, ti.second, 2); break;
        case 'I': put_num(&b, ti.hour % 12 == 0 ? 12 : ti.hour % 12, 2); break;
        case 'p': buf_append(&b, ti.hour < 12 ? "AM" : "PM", 2); break;
        case 'j': put_num(&b, ti.yearday, 3); break;
        case 'a': buf_append(&b, DAY_NAMES[ti.weekday], 3); break;
        case 'A': buf_appendf(&b, "%s", DAY_NAMES[ti.weekday]); break;
        case 'b': buf_append(&b, MONTH_NAMES[ti.month - 1], 3); break;
        case 'B': buf_appendf(&b, "%s", MONTH_NAMES[ti.month - 1]); break;
        case '%': buf_append(&b, "%", 1); break;
        default: NYA_ASSERT(0);
        }
    }
    ObjStr *r = str_new(I, b.data ? b.data : "", b.len);
    buf_free(&b);
    *out = V_OBJ(r);
    return true;
}

/* A parse failure at byte offset `off` of the text. */
static bool no_match(Interp *I, ObjStr *text, ObjStr *fmt, size_t off) {
    bool ascii;
    size_t pos = utf8_count(text->chars, off, &ascii);
    Buf tb, fb;
    if (!repr_text(I, V_OBJ(text), &tb)) return false;
    if (!repr_text(I, V_OBJ(fmt), &fb)) {
        buf_free(&tb);
        return false;
    }
    nya_raise(I, ERR_VALUE, "time.parse(): %s doesn't match the format %s (at position %d).",
              tb.data, fb.data, (int)pos);
    buf_free(&tb);
    buf_free(&fb);
    return false;
}

static bool field_range(Interp *I, const char *what, int v) {
    return nya_raise(I, ERR_VALUE, "time.parse(): %s %d is out of range.", what, v);
}

/* Reads between minw and maxw ASCII digits at *pos. */
static bool read_digits(const char *s, size_t len, size_t *pos, int minw, int maxw, int *out) {
    size_t i = *pos;
    int n = 0, v = 0;
    while (i < len && n < maxw && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i] - '0');
        i++;
        n++;
    }
    if (n < minw) return false;
    *pos = i;
    *out = v;
    return true;
}

/* Case-insensitive match of a full or three-letter name at *pos; *idx = its index. */
static bool read_name(const char *s, size_t len, size_t *pos, const char *const *names, int n,
                      int *idx) {
    for (int pass = 0; pass < 2; pass++) { /* full names first, then the abbreviations */
        for (int k = 0; k < n; k++) {
            size_t nl = pass == 0 ? strlen(names[k]) : 3;
            if (*pos + nl > len) continue;
            size_t j = 0;
            while (j < nl && tolower((unsigned char)s[*pos + j]) == tolower((unsigned char)names[k][j])) j++;
            if (j == nl) {
                *pos += nl;
                *idx = k;
                return true;
            }
        }
    }
    return false;
}

FN(t_parse) {
    BIND("time.parse", 2, "text", "fmt", "utc");
    ObjStr *text, *fmt;
    bool utc = false;
    if (!arg_str(I, "time.parse", "text", a[0], &text) ||
        !arg_str(I, "time.parse", "fmt", a[1], &fmt))
        return false;
    if (!IS_UNDEF(a[2]) && !arg_bool(I, "time.parse", "utc", a[2], &utc)) return false;
    if (!check_format(I, fmt)) return false;
    const char *s = text->chars;
    size_t len = text->len, pos = 0;
    int year = -1, month = -1, day = -1, hour = -1, minute = -1, second = -1, yday = -1;
    int hour12 = -1, pm = -1, tmp;
    for (size_t i = 0; i < fmt->len; i++) {
        char ch = fmt->chars[i];
        if (isspace((unsigned char)ch)) { /* whitespace in the format matches any run in the text */
            while (pos < len && isspace((unsigned char)s[pos])) pos++;
            continue;
        }
        if (ch != '%') {
            if (pos >= len || s[pos] != ch) return no_match(I, text, fmt, pos);
            pos++;
            continue;
        }
        char code = fmt->chars[++i];
        size_t start = pos;
        bool ok = true;
        switch (code) {
        case 'Y': ok = read_digits(s, len, &pos, 1, 4, &year); break;
        case 'y':
            ok = read_digits(s, len, &pos, 2, 2, &tmp);
            if (ok) year = tmp < 69 ? 2000 + tmp : 1900 + tmp;
            break;
        case 'm': ok = read_digits(s, len, &pos, 1, 2, &month); break;
        case 'd': ok = read_digits(s, len, &pos, 1, 2, &day); break;
        case 'H': ok = read_digits(s, len, &pos, 1, 2, &hour); break;
        case 'M': ok = read_digits(s, len, &pos, 1, 2, &minute); break;
        case 'S': ok = read_digits(s, len, &pos, 1, 2, &second); break;
        case 'I': ok = read_digits(s, len, &pos, 1, 2, &hour12); break;
        case 'j': ok = read_digits(s, len, &pos, 1, 3, &yday); break;
        case 'p':
            if (pos + 2 <= len && tolower((unsigned char)s[pos + 1]) == 'm' &&
                (tolower((unsigned char)s[pos]) == 'a' || tolower((unsigned char)s[pos]) == 'p')) {
                pm = tolower((unsigned char)s[pos]) == 'p';
                pos += 2;
            } else ok = false;
            break;
        case 'a':
        case 'A': ok = read_name(s, len, &pos, DAY_NAMES, 7, &tmp); break;
        case 'b':
        case 'B':
            ok = read_name(s, len, &pos, MONTH_NAMES, 12, &tmp);
            if (ok) month = tmp + 1;
            break;
        case '%':
            if (pos < len && s[pos] == '%') pos++;
            else ok = false;
            break;
        default: NYA_ASSERT(0);
        }
        if (!ok) return no_match(I, text, fmt, start);
    }
    if (pos < len) return no_match(I, text, fmt, pos);

    if (year == -1) year = 1970;
    if (year < 1 || year > 9999) return field_range(I, "year", year);
    if (month != -1 && (month < 1 || month > 12)) return field_range(I, "month", month);
    if (day != -1 && (day < 1 || day > 31)) return field_range(I, "day", day);
    if (hour12 != -1 && (hour12 < 1 || hour12 > 12)) return field_range(I, "hour", hour12);
    if (hour != -1 && hour > 23) return field_range(I, "hour", hour);
    if (minute != -1 && minute > 59) return field_range(I, "minute", minute);
    if (second != -1 && second > 59) return field_range(I, "second", second);
    if (yday != -1 && (yday < 1 || yday > (is_leap(year) ? 366 : 365)))
        return field_range(I, "yearday", yday);
    if (hour == -1 && hour12 != -1) hour = hour12 % 12 + (pm == 1 ? 12 : 0);
    if (hour == -1) hour = 0;
    if (minute == -1) minute = 0;
    if (second == -1) second = 0;

    int64_t days;
    if (yday != -1 && month == -1 && day == -1) {
        days = days_from_civil(year, 1, 1) + yday - 1;
    } else {
        if (month == -1) month = 1;
        if (day == -1) day = 1;
        if (day > days_in_month(year, month)) return field_range(I, "day", day);
        days = days_from_civil(year, month, day);
    }
    int64_t t = days * 86400 + (int64_t)hour * 3600 + minute * 60 + second;
    if (!utc) {
        int cy, cm, cd;
        civil_from_days(days, &cy, &cm, &cd);
        struct tm tmv;
        memset(&tmv, 0, sizeof tmv);
        tmv.tm_year = cy - 1900;
        tmv.tm_mon = cm - 1;
        tmv.tm_mday = cd;
        tmv.tm_hour = hour;
        tmv.tm_min = minute;
        tmv.tm_sec = second;
        int64_t r;
        if (!plat_local_to_utc(&tmv, &r) || r < 0) {
            Buf tb;
            if (!repr_text(I, V_OBJ(text), &tb)) return false;
            nya_raise(I, ERR_VALUE, "time.parse(): %s is out of range for local time.", tb.data);
            buf_free(&tb);
            return false;
        }
        t = r;
    }
    *out = V_FLOAT((double)t);
    return true;
}

/* ---- Stopwatch ---- */

typedef struct Stopwatch {
    double start, lap; /* monotonic seconds */
} Stopwatch;

static Stopwatch *sw_of(Value self) { return (Stopwatch *)AS_HANDLE(self)->data; }
static const HandleType STOPWATCH_TYPE;
/* Receiver check, first thing in every method: T.lap() or T.lap(5) is a TypeError, not a crash. */
#define SW_SELF(fname)                                                  \
    do {                                                                \
        void *d_;                                                       \
        if (!handle_self(I, self, &STOPWATCH_TYPE, fname, &d_)) return false; \
    } while (0)

FN(sw_elapsed) {
    SW_SELF("Stopwatch.elapsed");
    BIND0("Stopwatch.elapsed");
    *out = V_FLOAT(nya_monotonic() - sw_of(self)->start);
    return true;
}

FN(sw_lap) {
    SW_SELF("Stopwatch.lap");
    BIND0("Stopwatch.lap");
    Stopwatch *w = sw_of(self);
    double now = nya_monotonic();
    *out = V_FLOAT(now - w->lap);
    w->lap = now;
    return true;
}

FN(sw_reset) {
    SW_SELF("Stopwatch.reset");
    BIND0("Stopwatch.reset");
    Stopwatch *w = sw_of(self);
    w->start = w->lap = nya_monotonic();
    *out = V_VOID;
    return true;
}

static bool sw_repr(Interp *I, Value self, Buf *out) {
    buf_appendf(out, "<Stopwatch %.2fs>", nya_monotonic() - sw_of(self)->start);
    return true;
}

static const HandleType STOPWATCH_TYPE = {
    "Stopwatch", "time.stopwatch()", NULL, free, NULL, NULL, NULL, sw_repr, NULL,
};

FN(t_stopwatch) {
    BIND0("time.stopwatch");
    ObjClan *c = native_clan_get(I, "time.Stopwatch");
    NYA_ASSERT(c);
    Stopwatch *w = malloc(sizeof *w);
    if (!w) buf_oom();
    w->start = w->lap = nya_monotonic();
    return handle_new(I, c, w, out);
}

bool mod_time_init(Interp *I, ObjModule *m) {
    static const char *const fields[] = {"year",   "month",  "day",     "hour",
                                         "minute", "second", "weekday", "yearday"};
    ObjClan *parts = record_clan_new(I, "TimeParts", "time.local() and time.utc()", fields, 8);
    if (!native_clan_set(I, "time.TimeParts", parts)) return false;
    ObjClan *sw = handle_clan_new(I, &STOPWATCH_TYPE);
    if (!native_clan_set(I, "time.Stopwatch", sw)) return false;
    handle_method_add(I, sw, "elapsed", sw_elapsed);
    handle_method_add(I, sw, "lap", sw_lap);
    handle_method_add(I, sw, "reset", sw_reset);
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"now", "time.now", t_now}, {"now_ms", "time.now_ms", t_now_ms},
        {"sleep", "time.sleep", t_sleep}, {"monotonic", "time.monotonic", t_monotonic},
        {"perf_counter", "time.perf_counter", t_perf_counter}, {"local", "time.local", t_local},
        {"utc", "time.utc", t_utc}, {"format", "time.format", t_format},
        {"parse", "time.parse", t_parse}, {"elapsed", "time.elapsed", t_elapsed},
        {"stopwatch", "time.stopwatch", t_stopwatch},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    return true;
}
