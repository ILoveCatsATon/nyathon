/* str methods.
 *
 * Case conversion and the is_* tests look at ASCII letters only: bytes >= 0x80
 * (other scripts, accents) are left alone by upper/lower/title/swapcase and
 * count as letters for is_alpha/is_alnum. Positions (find, rfind, pad widths)
 * are in code points. `self` is always a str and is rooted by the caller. */
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "collections.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "object.h"
#include "types.h"
#include "ustr.h"

#ifdef NYA_FUZZ /* the fuzz build caps one result (see eval.c) */
#define MAX_RESULT_SIZE ((size_t)1 << 22)
#else
#define MAX_RESULT_SIZE ((size_t)1 << 30)
#endif

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

static bool is_ws(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}
static bool is_up(unsigned char c) { return c >= 'A' && c <= 'Z'; }
static bool is_low(unsigned char c) { return c >= 'a' && c <= 'z'; }
static bool is_alpha_b(unsigned char c) { return is_up(c) || is_low(c) || c >= 0x80; }
static bool is_digit_b(unsigned char c) { return c >= '0' && c <= '9'; }
static unsigned char up(unsigned char c) { return is_low(c) ? (unsigned char)(c - 32) : c; }
static unsigned char low(unsigned char c) { return is_up(c) ? (unsigned char)(c + 32) : c; }

/* Turns the buffer into a str result and frees it. */
static bool done(Interp *I, Buf *b, Value *out) {
    *out = V_OBJ(str_new(I, b->data ? b->data : "", b->len));
    buf_free(b);
    return true;
}

static void push_piece(Interp *I, ObjList *l, const char *p, size_t n) {
    list_push(I, l, V_OBJ(str_new(I, p, n))); /* p points into a rooted str */
}

/* Index of nd in h at or after `from`, or (size_t)-1. */
static size_t find_bytes(const char *h, size_t hn, const char *nd, size_t nn, size_t from) {
    if (nn == 0) return from <= hn ? from : (size_t)-1;
    if (nn > hn) return (size_t)-1;
    for (size_t i = from; i + nn <= hn; i++)
        if (h[i] == nd[0] && memcmp(h + i, nd, nn) == 0) return i;
    return (size_t)-1;
}

/* ---- case ---- */

enum { CASE_UPPER, CASE_LOWER, CASE_TITLE, CASE_CAPITALIZE, CASE_SWAP };

static bool change_case(Interp *I, Value self, Value *out, int mode) {
    ObjStr *s = AS_STR(self);
    Buf b;
    buf_init(&b);
    bool prev_alpha = false;
    for (size_t i = 0; i < s->len; i++) {
        unsigned char c = (unsigned char)s->chars[i], r = c;
        switch (mode) {
        case CASE_UPPER: r = up(c); break;
        case CASE_LOWER: r = low(c); break;
        case CASE_SWAP: r = is_up(c) ? low(c) : up(c); break;
        case CASE_TITLE: r = prev_alpha ? low(c) : up(c); break;
        default: r = i == 0 ? up(c) : low(c); break;
        }
        prev_alpha = is_alpha_b(c);
        buf_append(&b, (char *)&r, 1);
    }
    return done(I, &b, out);
}

FN(m_upper) { BIND0("upper"); return change_case(I, self, out, CASE_UPPER); }
FN(m_lower) { BIND0("lower"); return change_case(I, self, out, CASE_LOWER); }
FN(m_title) { BIND0("title"); return change_case(I, self, out, CASE_TITLE); }
FN(m_capitalize) { BIND0("capitalize"); return change_case(I, self, out, CASE_CAPITALIZE); }
FN(m_swapcase) { BIND0("swapcase"); return change_case(I, self, out, CASE_SWAP); }

/* ---- trim ---- */

static bool trim_with(Interp *I, Value self, Value *out, bool left, bool right) {
    ObjStr *s = AS_STR(self);
    size_t a = 0, e = s->len;
    if (left)
        while (a < e && is_ws((unsigned char)s->chars[a])) a++;
    if (right)
        while (e > a && is_ws((unsigned char)s->chars[e - 1])) e--;
    *out = V_OBJ(str_new(I, s->chars + a, e - a));
    return true;
}

FN(m_trim) { BIND0("trim"); return trim_with(I, self, out, true, true); }
FN(m_trim_start) { BIND0("trim_start"); return trim_with(I, self, out, true, false); }
FN(m_trim_end) { BIND0("trim_end"); return trim_with(I, self, out, false, true); }

/* ---- split, lines, join ---- */

FN(m_split) {
    BIND("split", 0, "sep", "max");
    int64_t max = -1;
    if (!IS_UNDEF(a[1]) && !arg_int(I, "split", "max", a[1], &max)) return false;
    ObjStr *s = AS_STR(self), *sep = NULL;
    if (!IS_UNDEF(a[0]) && !IS_VOID(a[0])) {
        if (!arg_str(I, "split", "sep", a[0], &sep)) return false;
        if (sep->len == 0)
            return nya_raise(I, ERR_VALUE, "split() needs a separator that isn't empty.");
    }
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    size_t i = 0, n = s->len;
    int64_t splits = 0;
    if (!sep) {
        for (;;) {
            while (i < n && is_ws((unsigned char)s->chars[i])) i++;
            if (i >= n) break;
            if (max >= 0 && splits >= max) {
                push_piece(I, l, s->chars + i, n - i);
                break;
            }
            size_t j = i;
            while (j < n && !is_ws((unsigned char)s->chars[j])) j++;
            push_piece(I, l, s->chars + i, j - i);
            i = j;
            splits++;
        }
    } else {
        for (;;) {
            size_t hit = (max >= 0 && splits >= max)
                             ? (size_t)-1
                             : find_bytes(s->chars, n, sep->chars, sep->len, i);
            if (hit == (size_t)-1) {
                push_piece(I, l, s->chars + i, n - i);
                break;
            }
            push_piece(I, l, s->chars + i, hit - i);
            i = hit + sep->len;
            splits++;
        }
    }
    UNROOT(I, 1);
    *out = V_OBJ(l);
    return true;
}

FN(m_lines) {
    BIND0("lines");
    ObjStr *s = AS_STR(self);
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    size_t i = 0, n = s->len;
    while (i < n) {
        size_t j = i;
        while (j < n && s->chars[j] != '\n' && s->chars[j] != '\r') j++;
        push_piece(I, l, s->chars + i, j - i);
        if (j < n && s->chars[j] == '\r' && j + 1 < n && s->chars[j + 1] == '\n') j++;
        i = j + 1;
    }
    UNROOT(I, 1);
    *out = V_OBJ(l);
    return true;
}

/* sep.join(items): every item is shown as text. */
FN(m_join) {
    BIND("join", 1, "items");
    ObjList *items;
    if (!collect_items(I, a[0], I->cur_node, &items)) return false;
    ObjStr *sep = AS_STR(self);
    ROOT(I, V_OBJ(items));
    Buf b;
    buf_init(&b);
    for (int i = 0; i < items->count; i++) {
        if (i) buf_append(&b, sep->chars, sep->len);
        if (!value_str(I, items->items[i], &b)) {
            buf_free(&b);
            UNROOT(I, 1);
            return false;
        }
    }
    UNROOT(I, 1);
    return done(I, &b, out);
}

/* ---- replace, find, count, tests ---- */

FN(m_replace) {
    BIND("replace", 2, "old", "new", "count");
    ObjStr *s = AS_STR(self), *old, *nw;
    int64_t count = -1;
    if (!arg_str(I, "replace", "old", a[0], &old) || !arg_str(I, "replace", "new", a[1], &nw))
        return false;
    if (!IS_UNDEF(a[2]) && !arg_int(I, "replace", "count", a[2], &count)) return false;
    if (old->len == 0)
        return nya_raise(I, ERR_VALUE, "replace() needs something to look for that isn't empty.");
    Buf b;
    buf_init(&b);
    size_t i = 0;
    int64_t done_n = 0;
    while (count < 0 || done_n < count) {
        size_t hit = find_bytes(s->chars, s->len, old->chars, old->len, i);
        if (hit == (size_t)-1) break;
        buf_append(&b, s->chars + i, hit - i);
        buf_append(&b, nw->chars, nw->len);
        i = hit + old->len;
        done_n++;
        if (b.len > MAX_RESULT_SIZE) {
            buf_free(&b);
            return check_size(I, (size_t)1 << 31);
        }
    }
    buf_append(&b, s->chars + i, s->len - i);
    return done(I, &b, out);
}

static int64_t cp_index(ObjStr *s, size_t byte) {
    return s->ascii ? (int64_t)byte : (int64_t)utf8_count(s->chars, byte, NULL);
}

FN(m_find) {
    BIND("find", 1, "text");
    ObjStr *s = AS_STR(self), *t;
    if (!arg_str(I, "find", "text", a[0], &t)) return false;
    size_t hit = find_bytes(s->chars, s->len, t->chars, t->len, 0);
    *out = V_INT(hit == (size_t)-1 ? -1 : cp_index(s, hit));
    return true;
}

FN(m_rfind) {
    BIND("rfind", 1, "text");
    ObjStr *s = AS_STR(self), *t;
    if (!arg_str(I, "rfind", "text", a[0], &t)) return false;
    size_t hit = (size_t)-1;
    if (t->len <= s->len)
        for (size_t i = s->len - t->len + 1; i-- > 0;)
            if (memcmp(s->chars + i, t->chars, t->len) == 0) { hit = i; break; }
    *out = V_INT(hit == (size_t)-1 ? -1 : cp_index(s, hit));
    return true;
}

FN(m_count) {
    BIND("count", 1, "text");
    ObjStr *s = AS_STR(self), *t;
    if (!arg_str(I, "count", "text", a[0], &t)) return false;
    if (t->len == 0) { *out = V_INT((int64_t)s->ncp + 1); return true; }
    int64_t n = 0;
    size_t i = 0;
    for (;;) {
        size_t hit = find_bytes(s->chars, s->len, t->chars, t->len, i);
        if (hit == (size_t)-1) break;
        n++;
        i = hit + t->len;
    }
    *out = V_INT(n);
    return true;
}

FN(m_contains) {
    BIND("contains", 1, "text");
    ObjStr *s = AS_STR(self), *t;
    if (!arg_str(I, "contains", "text", a[0], &t)) return false;
    *out = V_BOOL(find_bytes(s->chars, s->len, t->chars, t->len, 0) != (size_t)-1);
    return true;
}

FN(m_starts_with) {
    BIND("starts_with", 1, "prefix");
    ObjStr *s = AS_STR(self), *t;
    if (!arg_str(I, "starts_with", "prefix", a[0], &t)) return false;
    *out = V_BOOL(t->len <= s->len && memcmp(s->chars, t->chars, t->len) == 0);
    return true;
}

FN(m_ends_with) {
    BIND("ends_with", 1, "suffix");
    ObjStr *s = AS_STR(self), *t;
    if (!arg_str(I, "ends_with", "suffix", a[0], &t)) return false;
    *out = V_BOOL(t->len <= s->len && memcmp(s->chars + s->len - t->len, t->chars, t->len) == 0);
    return true;
}

enum { T_DIGIT, T_ALPHA, T_ALNUM, T_SPACE, T_UPPER, T_LOWER };

static bool char_test(Value self, int kind) {
    ObjStr *s = AS_STR(self);
    if (s->len == 0) return false;
    bool cased = false;
    for (size_t i = 0; i < s->len; i++) {
        unsigned char c = (unsigned char)s->chars[i];
        switch (kind) {
        case T_DIGIT: if (!is_digit_b(c)) return false; break;
        case T_ALPHA: if (!is_alpha_b(c)) return false; break;
        case T_ALNUM: if (!is_alpha_b(c) && !is_digit_b(c)) return false; break;
        case T_SPACE: if (!is_ws(c)) return false; break;
        case T_UPPER:
            if (is_low(c)) return false;
            if (is_up(c)) cased = true;
            break;
        default:
            if (is_up(c)) return false;
            if (is_low(c)) cased = true;
            break;
        }
    }
    return kind == T_UPPER || kind == T_LOWER ? cased : true;
}

FN(m_is_digit) { BIND0("is_digit"); *out = V_BOOL(char_test(self, T_DIGIT)); return true; }
FN(m_is_alpha) { BIND0("is_alpha"); *out = V_BOOL(char_test(self, T_ALPHA)); return true; }
FN(m_is_alnum) { BIND0("is_alnum"); *out = V_BOOL(char_test(self, T_ALNUM)); return true; }
FN(m_is_space) { BIND0("is_space"); *out = V_BOOL(char_test(self, T_SPACE)); return true; }
FN(m_is_upper) { BIND0("is_upper"); *out = V_BOOL(char_test(self, T_UPPER)); return true; }
FN(m_is_lower) { BIND0("is_lower"); *out = V_BOOL(char_test(self, T_LOWER)); return true; }

/* ---- padding, repeat, reverse, format ---- */

static bool pad_with(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out,
                     const char *fname, int mode) {
    BIND(fname, 1, "width", "fill");
    ObjStr *s = AS_STR(self), *fill = NULL;
    int64_t width;
    if (!arg_int(I, fname, "width", a[0], &width)) return false;
    if (!IS_UNDEF(a[1])) {
        if (!arg_str(I, fname, "fill", a[1], &fill)) return false;
        if (fill->ncp != 1)
            return nya_raise(I, ERR_VALUE, "%s() needs a fill of exactly one character.", fname);
    }
    int64_t n = width - (int64_t)s->ncp;
    if (n <= 0) {
        *out = self;
        return true;
    }
    if (!check_size(I, (size_t)n)) return false;
    int64_t left = mode == 0 ? n : mode == 1 ? 0 : n / 2 + (n & width & 1);
    int64_t right = n - left;
    const char *fc = fill ? fill->chars : " ";
    size_t fl = fill ? fill->len : 1;
    Buf b;
    buf_init(&b);
    for (int64_t i = 0; i < left; i++) buf_append(&b, fc, fl);
    buf_append(&b, s->chars, s->len);
    for (int64_t i = 0; i < right; i++) buf_append(&b, fc, fl);
    return done(I, &b, out);
}

FN(m_pad_left) { return pad_with(I, self, argc, argv, kwargs, out, "pad_left", 0); }
FN(m_pad_right) { return pad_with(I, self, argc, argv, kwargs, out, "pad_right", 1); }
FN(m_center) { return pad_with(I, self, argc, argv, kwargs, out, "center", 2); }

FN(m_repeat) {
    BIND("repeat", 1, "n");
    ObjStr *s = AS_STR(self);
    int64_t n;
    if (!arg_int(I, "repeat", "n", a[0], &n)) return false;
    if (n < 0)
        return nya_raise(I, ERR_VALUE, "repeat() needs a number that isn't negative, got %lld.",
                         (long long)n);
    if (s->len == 0) {
        *out = self;
        return true;
    }
    if (s->len && (uint64_t)n > (uint64_t)MAX_RESULT_SIZE / s->len) return check_size(I, (size_t)1 << 31);
    Buf b;
    buf_init(&b);
    for (int64_t i = 0; i < n; i++) buf_append(&b, s->chars, s->len);
    return done(I, &b, out);
}

FN(m_reverse) {
    BIND0("reverse");
    ObjStr *s = AS_STR(self);
    Buf b;
    buf_init(&b);
    if (s->ascii) {
        for (size_t i = s->len; i-- > 0;) buf_append(&b, s->chars + i, 1);
    } else {
        size_t *offs = malloc(size_mul(s->ncp + 1, sizeof(size_t)));
        if (!offs) buf_oom();
        size_t off = 0;
        for (size_t i = 0; i < s->ncp; i++) {
            offs[i] = off;
            off += utf8_offset(s->chars + off, s->len - off, false, 1);
        }
        offs[s->ncp] = s->len;
        for (size_t i = s->ncp; i-- > 0;) buf_append(&b, s->chars + offs[i], offs[i + 1] - offs[i]);
        free(offs);
    }
    return done(I, &b, out);
}

/* "Hi {name}".format({"name": "Mochi"}): runtime substitution for templates kept in
 * raw strings. {{ and }} are literal braces; {name:spec} formats like a template. */
FN(m_format) {
    BIND("format", 1, "values");
    if (!IS_DICT(a[0]))
        return nya_raise(I, ERR_TYPE, "format() argument 'values' must be a dict, got %s.",
                         value_type_name(a[0]));
    ObjStr *s = AS_STR(self);
    ObjDict *d = AS_DICT(a[0]);
    Buf b;
    buf_init(&b);
    size_t i = 0, n = s->len;
    while (i < n) {
        char c = s->chars[i];
        if (c == '{' && i + 1 < n && s->chars[i + 1] == '{') { buf_append(&b, "{", 1); i += 2; continue; }
        if (c == '}' && i + 1 < n && s->chars[i + 1] == '}') { buf_append(&b, "}", 1); i += 2; continue; }
        if (c == '}') {
            buf_free(&b);
            return nya_raise(I, ERR_VALUE, "format() found a '}' without a matching '{'.");
        }
        if (c != '{') { buf_append(&b, &c, 1); i++; continue; }
        size_t j = i + 1;
        while (j < n && s->chars[j] != '}') j++;
        if (j >= n) {
            buf_free(&b);
            return nya_raise(I, ERR_VALUE, "format() found a '{' that isn't closed.");
        }
        const char *name = s->chars + i + 1;
        size_t nl = j - i - 1, kl = nl;
        const char *spec = NULL;
        size_t sl = 0;
        for (size_t k = 0; k < nl; k++)
            if (name[k] == ':') { kl = k; spec = name + k + 1; sl = nl - k - 1; break; }
        Value *v = table_get_str(&d->t, name, kl, str_hash_bytes(name, kl));
        if (!v) {
            buf_free(&b);
            Value key = V_OBJ(str_new(I, name, kl));
            ROOT(I, key);
            key_error(I, a[0], key);
            UNROOT(I, 1);
            return false;
        }
        bool ok = spec ? format_spec(I, *v, spec, (int)sl, &b) : value_str(I, *v, &b);
        if (!ok) {
            buf_free(&b);
            return false;
        }
        i = j + 1;
    }
    return done(I, &b, out);
}

void str_methods_init(Interp *I) {
    static const struct { const char *name; NativeFn fn; } T[] = {
        {"upper", m_upper}, {"lower", m_lower}, {"title", m_title},
        {"capitalize", m_capitalize}, {"swapcase", m_swapcase}, {"trim", m_trim},
        {"trim_start", m_trim_start}, {"trim_end", m_trim_end}, {"split", m_split},
        {"lines", m_lines}, {"join", m_join}, {"replace", m_replace}, {"find", m_find},
        {"rfind", m_rfind}, {"count", m_count}, {"contains", m_contains},
        {"starts_with", m_starts_with}, {"ends_with", m_ends_with},
        {"is_digit", m_is_digit}, {"is_alpha", m_is_alpha}, {"is_alnum", m_is_alnum},
        {"is_space", m_is_space}, {"is_upper", m_is_upper}, {"is_lower", m_is_lower},
        {"pad_left", m_pad_left}, {"pad_right", m_pad_right}, {"center", m_center},
        {"repeat", m_repeat}, {"reverse", m_reverse}, {"format", m_format},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) method_add(I, TY_STR, T[i].name, T[i].fn);
}
