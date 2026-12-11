/* Built-in module `regex`, a wrapper around src/regex_engine.c.
 * The engine works on byte offsets; everything the user sees (Match.start/end) is code points,
 * computed once at match_make with a forward-only Cursor (only the bytes since the previous match
 * are converted); find_all/replace/split slice by bytes.
 * Every regex_exec call gets a fresh budget of RX_STEP_LIMIT plus 4 steps per remaining text byte
 * (shared by its start positions only).
 * Empty matches follow Python 3.7+: after an empty match the next search starts at the same
 * place with RX_NOEMPTY (a match empty at that place is rejected, later places may be empty). */
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "call.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "interp.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "regex_engine.h"
#include "table.h"
#include "ustr.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

#define UNSET_CAP ((size_t)-1)
#define STEPS_TEXT "The pattern needed more than 1000000 steps on this text; simplify it."

typedef struct {
    Regex *re;
    ObjStr *pattern;
    int flags;
} RxData;

typedef struct {
    ObjStr *text;   /* the whole subject */
    ObjHandle *rx;  /* the Regex handle (keeps the pattern alive; group names) */
    size_t *caps;   /* 2 * (groups + 1) byte offsets */
    size_t start_cp, end_cp; /* code point offsets of the whole match, fixed at creation */
} MatchData;

static const HandleType REGEX_TYPE, MATCH_TYPE;

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) buf_oom();
    return p;
}

static Regex *rx_of(ObjHandle *h) { return ((RxData *)h->data)->re; }

/* ---- display ---------------------------------------------------------------------------- */

/* "text" between double quotes; control characters shown as \n \t \r or \xHH (the text itself is
 * not otherwise escaped, so a pattern reads like the one that was typed). */
static void append_quoted(Buf *out, const char *s, size_t len) {
    buf_append(out, "\"", 1);
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"') buf_append(out, "\\\"", 2);
        else if (c == '\n') buf_append(out, "\\n", 2);
        else if (c == '\t') buf_append(out, "\\t", 2);
        else if (c == '\r') buf_append(out, "\\r", 2);
        else if (c < 0x20 || c == 0x7f) buf_appendf(out, "\\x%02x", c);
        else buf_append(out, (const char *)&c, 1);
    }
    buf_append(out, "\"", 1);
}

/* Forward-only byte -> code point cursor: each step converts only the bytes since the last one. */
typedef struct {
    size_t b, cp;
} Cursor;

static size_t cursor_to(Cursor *c, const ObjStr *s, size_t byte) {
    if (s->ascii) return byte;
    NYA_ASSERT(byte >= c->b);
    c->cp += utf8_count(s->chars + c->b, byte - c->b, NULL);
    c->b = byte;
    return c->cp;
}

static bool regex_repr(Interp *I, Value self, Buf *out) {
    (void)I;
    RxData *d = (RxData *)AS_HANDLE(self)->data;
    buf_append(out, "<Regex ", 7);
    append_quoted(out, d->pattern->chars, d->pattern->len);
    buf_append(out, ">", 1);
    return true;
}

static bool match_repr(Interp *I, Value self, Buf *out) {
    (void)I;
    MatchData *m = (MatchData *)AS_HANDLE(self)->data;
    buf_append(out, "<Match ", 7);
    append_quoted(out, m->text->chars + m->caps[0], m->caps[1] - m->caps[0]);
    buf_appendf(out, " at %zu..%zu>", m->start_cp, m->end_cp);
    return true;
}

/* ---- handle plumbing -------------------------------------------------------------------- */

static void regex_data_free(void *p) {
    RxData *d = (RxData *)p;
    if (!d) return;
    regex_free(d->re);
    free(d);
}
static void regex_data_mark(Interp *I, void *p) { gc_mark_obj(I, (Obj *)((RxData *)p)->pattern); }

static void match_data_free(void *p) {
    MatchData *m = (MatchData *)p;
    if (!m) return;
    free(m->caps);
    free(m);
}
static void match_data_mark(Interp *I, void *p) {
    MatchData *m = (MatchData *)p;
    gc_mark_obj(I, (Obj *)m->text);
    gc_mark_obj(I, (Obj *)m->rx);
}

static int regex_get(Interp *I, Value self, ObjStr *name, Value *out) {
    RxData *d = (RxData *)AS_HANDLE(self)->data;
    (void)I;
    if (name->len == 7 && memcmp(name->chars, "pattern", 7) == 0) { *out = V_OBJ(d->pattern); return 1; }
    if (name->len == 5 && memcmp(name->chars, "flags", 5) == 0) { *out = V_INT(d->flags); return 1; }
    return 0;
}

static int match_get(Interp *I, Value self, ObjStr *name, Value *out) {
    MatchData *m = (MatchData *)AS_HANDLE(self)->data;
    if (name->len == 4 && memcmp(name->chars, "text", 4) == 0) {
        ObjStr *s = str_new(I, m->text->chars + m->caps[0], m->caps[1] - m->caps[0]);
        *out = V_OBJ(s);
        return 1;
    }
    if (name->len == 5 && memcmp(name->chars, "start", 5) == 0) {
        *out = V_INT((int64_t)m->start_cp);
        return 1;
    }
    if (name->len == 3 && memcmp(name->chars, "end", 3) == 0) {
        *out = V_INT((int64_t)m->end_cp);
        return 1;
    }
    return 0;
}

static const char *const REGEX_ATTRS[] = {"pattern", "flags", NULL};
static const char *const MATCH_ATTRS[] = {"text", "start", "end", NULL};

static const HandleType REGEX_TYPE = {
    "Regex", "regex.compile()", NULL, regex_data_free, regex_data_mark, regex_get, NULL, regex_repr, REGEX_ATTRS,
};
static const HandleType MATCH_TYPE = {
    "Match", "regex.search()", NULL, match_data_free, match_data_mark, match_get, NULL, match_repr, MATCH_ATTRS,
};

/* New Match (caps are copied). rx and text must be rooted by the caller. *out unrooted. */
static bool match_make(Interp *I, ObjHandle *rx, ObjStr *text, const size_t *caps, Cursor *cur, Value *out) {
    ObjClan *c = native_clan_get(I, "regex.Match");
    NYA_ASSERT(c);
    size_t n = 2 * ((size_t)regex_groups(rx_of(rx)) + 1);
    MatchData *m = xmalloc(sizeof *m);
    m->text = text;
    m->start_cp = cursor_to(cur, text, caps[0]);
    m->end_cp = cursor_to(cur, text, caps[1]);
    m->rx = rx;
    m->caps = xmalloc(n * sizeof(size_t));
    memcpy(m->caps, caps, n * sizeof(size_t));
    if (!handle_new(I, c, m, out)) {
        match_data_free(m);
        return false;
    }
    return true;
}

/* ---- compiling -------------------------------------------------------------------------- */

#define ALL_FLAGS (RX_IGNORE_CASE | RX_MULTILINE | RX_DOTALL)

static bool check_flags(Interp *I, const char *fname, Value v, int *out) {
    *out = 0;
    if (v.type == VAL_UNDEF) return true;
    int64_t f;
    if (!arg_int(I, fname, "flags", v, &f)) return false;
    if (f < 0 || (f & ~(int64_t)ALL_FLAGS) != 0)
        return nya_raise(I, ERR_VALUE,
                         "%s() flags must be made of regex.IGNORE_CASE, regex.MULTILINE and "
                         "regex.DOTALL, got %lld.",
                         fname, (long long)f);
    *out = (int)f;
    return true;
}

/* Compiles `pat` into a new Regex handle (*out unrooted). */
static bool rx_compile(Interp *I, ObjStr *pat, int flags, ObjHandle **out) {
    char err[256];
    int pos = 0;
    Regex *re = regex_compile(pat->chars, pat->len, flags, err, sizeof err, &pos);
    if (!re) return nya_raise(I, ERR_REGEX, "%s (position %d).", err, pos);
    RxData *d = xmalloc(sizeof *d);
    d->re = re;
    d->pattern = pat;
    d->flags = flags;
    ObjClan *c = native_clan_get(I, "regex.Regex");
    NYA_ASSERT(c);
    Value v;
    ROOT(I, V_OBJ(pat));
    bool ok = handle_new(I, c, d, &v);
    UNROOT(I, 1);
    if (!ok) {
        regex_data_free(d);
        return false;
    }
    *out = AS_HANDLE(v);
    return true;
}

/* `patv` is a str or a Regex; `flagsv` is the flags argument (UNDEF when not given). */
static bool rx_resolve(Interp *I, const char *fname, Value patv, Value flagsv, ObjHandle **out) {
    int flags;
    if (!check_flags(I, fname, flagsv, &flags)) return false;
    if (IS_HANDLE(patv) && AS_HANDLE(patv)->type == &REGEX_TYPE) {
        if (flags != 0) return nya_raise(I, ERR_VALUE, "%s() can't take flags with a compiled Regex.", fname);
        *out = AS_HANDLE(patv);
        return true;
    }
    if (!IS_STR(patv))
        return nya_raise(I, ERR_TYPE, "%s() argument 'pattern' must be a str or a Regex, got %s.", fname,
                         value_type_name(patv));
    return rx_compile(I, AS_STR(patv), flags, out);
}

/* ---- searching -------------------------------------------------------------------------- */

/* One regex_exec call with a fresh budget: 1 match / 0 none / -1 error raised. */
static int rx_exec(Interp *I, ObjHandle *rx, ObjStr *s, size_t start, int mode, size_t *caps) {
    /* RX_STEP_LIMIT plus 4 steps per remaining byte (clamped: long is 32 bits on Windows), so
     * the cost of trying every start position scales with the text. */
    size_t extra = 4 * (s->len - (start < s->len ? start : s->len));
    long steps = extra > 1000000000UL ? 1000000000L + RX_STEP_LIMIT : RX_STEP_LIMIT + (long)extra;
    int r = regex_exec(rx_of(rx), s->chars, s->len, start, mode, caps, &steps);
    if (r < 0) {
        nya_raise(I, ERR_REGEX, STEPS_TEXT);
        return -1;
    }
    return r;
}

/* Walks successive matches of one Regex over one subject. */
typedef struct {
    size_t pos;
    bool noempty;
    bool done;
} Scan;

/* 1 match (caps filled) / 0 no more / -1 error. */
static int scan_next(Interp *I, ObjHandle *rx, ObjStr *s, Scan *sc, size_t *caps) {
    if (sc->done) return 0;
    int r = rx_exec(I, rx, s, sc->pos, sc->noempty ? (RX_SEARCH | RX_NOEMPTY) : RX_SEARCH, caps);
    if (r <= 0) {
        sc->done = true;
        return r;
    }
    sc->pos = caps[1];
    sc->noempty = caps[1] == caps[0];
    return 1;
}

static bool do_find(Interp *I, ObjHandle *rx, ObjStr *s, int mode, Value *out) {
    size_t *caps = xmalloc(2 * ((size_t)regex_groups(rx_of(rx)) + 1) * sizeof(size_t));
    ROOT(I, V_OBJ(rx));
    ROOT(I, V_OBJ(s));
    int r = rx_exec(I, rx, s, 0, mode, caps);
    bool ok = r >= 0;
    if (r == 1) {
        Cursor cur = {0, 0};
        ok = match_make(I, rx, s, caps, &cur, out);
    }
    else if (r == 0) *out = V_VOID;
    UNROOT(I, 2);
    free(caps);
    return ok;
}

static bool do_find_all(Interp *I, ObjHandle *rx, ObjStr *s, Value *out) {
    size_t *caps = xmalloc(2 * ((size_t)regex_groups(rx_of(rx)) + 1) * sizeof(size_t));
    ROOT(I, V_OBJ(rx));
    ROOT(I, V_OBJ(s));
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    Scan sc = {0, false, false};
    bool ok = true;
    for (;;) {
        int r = scan_next(I, rx, s, &sc, caps);
        if (r < 0) { ok = false; break; }
        if (r == 0) break;
        ObjStr *piece = str_new(I, s->chars + caps[0], caps[1] - caps[0]);
        list_push(I, l, V_OBJ(piece));
    }
    UNROOT(I, 3);
    free(caps);
    if (ok) *out = V_OBJ(l);
    return ok;
}

static bool do_split(Interp *I, ObjHandle *rx, ObjStr *s, int64_t max, Value *out) {
    size_t *caps = xmalloc(2 * ((size_t)regex_groups(rx_of(rx)) + 1) * sizeof(size_t));
    ROOT(I, V_OBJ(rx));
    ROOT(I, V_OBJ(s));
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    Scan sc = {0, false, max == 0};
    size_t last = 0;
    int64_t splits = 0;
    bool ok = true;
    while (max < 0 || splits < max) {
        int r = scan_next(I, rx, s, &sc, caps);
        if (r < 0) { ok = false; break; }
        if (r == 0) break;
        ObjStr *piece = str_new(I, s->chars + last, caps[0] - last);
        list_push(I, l, V_OBJ(piece));
        last = caps[1];
        splits++;
    }
    if (ok) {
        ObjStr *piece = str_new(I, s->chars + last, s->len - last);
        list_push(I, l, V_OBJ(piece));
    }
    UNROOT(I, 3);
    free(caps);
    if (ok) *out = V_OBJ(l);
    return ok;
}

/* ---- replace ---------------------------------------------------------------------------- */

typedef struct {
    const char *lit; /* literal text (points into the repl str) when group < 0 */
    size_t len;
    int group;       /* group number, or -1 for a literal */
} Piece;

static bool is_name_start(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool is_name_char(char c) { return is_name_start(c) || (c >= '0' && c <= '9'); }

/* Checks a group number against the pattern (IndexError text of Match.group). */
static bool no_group(Interp *I, int64_t n, int ngroups) {
    return nya_raise(I, ERR_INDEX, "No group %lld; this pattern has %d.", (long long)n, ngroups);
}

/* IndexError naming the whole group name (control characters, NUL included, shown as \xHH). */
static bool no_group_named(Interp *I, const char *name, size_t n) {
    Buf b;
    buf_init(&b);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f) buf_appendf(&b, "\\x%02x", c);
        else buf_append(&b, (const char *)&c, 1);
    }
    buf_append(&b, "", 1);
    nya_raise(I, ERR_INDEX, "No group named '%s'.", b.data);
    buf_free(&b);
    return false;
}

/* Splits the replacement text into pieces, validating every group reference up front.
 * *out is malloc'd (free it), *n its count. false = error raised. */
static bool parse_template(Interp *I, ObjStr *repl, const Regex *re, Piece **out, size_t *n) {
    size_t cap = 8, cnt = 0;
    Piece *p = xmalloc(cap * sizeof *p);
    const char *s = repl->chars;
    size_t len = repl->len, i = 0, lit_start = 0;
    int ng = regex_groups(re);
#define PUSH(piece)                                                       \
    do {                                                                  \
        if (cnt == cap) {                                                 \
            cap *= 2;                                                     \
            p = realloc(p, cap * sizeof *p);                              \
            if (!p) buf_oom();                                            \
        }                                                                 \
        p[cnt++] = (piece);                                               \
    } while (0)
#define FLUSH(upto)                                                       \
    do {                                                                  \
        if ((upto) > lit_start) PUSH(((Piece){s + lit_start, (upto) - lit_start, -1})); \
    } while (0)
    while (i < len) {
        if (s[i] != '$') { i++; continue; }
        size_t j = i + 1;
        if (j < len && s[j] == '$') { /* $$ -> one literal $ */
            FLUSH(i + 1);
            i = lit_start = j + 1;
            continue;
        }
        int64_t grp = -1;
        size_t end = 0;
        if (j < len && s[j] >= '0' && s[j] <= '9') {
            int64_t v = 0;
            size_t k = j;
            while (k < len && s[k] >= '0' && s[k] <= '9') {
                if (v < 1000000) v = v * 10 + (s[k] - '0');
                k++;
            }
            grp = v;
            end = k;
            if (grp > ng) { free(p); return no_group(I, grp, ng); }
        } else if (j < len && s[j] == '{') {
            size_t k = j + 1;
            while (k < len && s[k] != '}') k++;
            if (k < len && k > j + 1) {
                bool digits = true, name = is_name_start(s[j + 1]);
                for (size_t t = j + 1; t < k; t++) {
                    if (s[t] < '0' || s[t] > '9') digits = false;
                    if (!is_name_char(s[t])) name = false;
                }
                if (digits) {
                    int64_t v = 0;
                    for (size_t t = j + 1; t < k; t++)
                        if (v < 1000000) v = v * 10 + (s[t] - '0');
                    grp = v;
                    end = k + 1;
                    if (grp > ng) { free(p); return no_group(I, grp, ng); }
                } else if (name) {
                    size_t nl = k - (j + 1);
                    char *nm = xmalloc(nl + 1);
                    memcpy(nm, s + j + 1, nl);
                    nm[nl] = '\0';
                    int idx = regex_group_index(re, nm);
                    free(nm);
                    if (idx < 0) {
                        free(p);
                        return no_group_named(I, s + j + 1, nl);
                    }
                    grp = idx;
                    end = k + 1;
                }
            }
        }
        if (grp < 0) { i++; continue; } /* any other $ is literal */
        FLUSH(i);
        PUSH(((Piece){NULL, 0, (int)grp}));
        i = lit_start = end;
    }
    FLUSH(len);
#undef PUSH
#undef FLUSH
    *out = p;
    *n = cnt;
    return true;
}

static bool do_replace(Interp *I, const char *fname, ObjHandle *rx, ObjStr *s, Value repl, int64_t count,
                       Value *out) {
    Piece *pieces = NULL;
    size_t npieces = 0;
    bool use_fn = !IS_STR(repl);
    if (use_fn) {
        if (!(IS_FUNCTION(repl) || IS_NATIVE(repl) || IS_BOUND(repl) || IS_CLAN(repl) ||
              (IS_VARIANT(repl) && AS_VARIANT(repl)->is_ctor)))
            return nya_raise(I, ERR_TYPE, "%s() argument 'repl' must be a str or a function, got %s.",
                             fname, value_type_name(repl));
    } else if (!parse_template(I, AS_STR(repl), rx_of(rx), &pieces, &npieces)) {
        return false;
    }
    size_t *caps = xmalloc(2 * ((size_t)regex_groups(rx_of(rx)) + 1) * sizeof(size_t));
    ROOT(I, V_OBJ(rx));
    ROOT(I, V_OBJ(s));
    ROOT(I, repl);
    Buf b;
    buf_init(&b);
    Scan sc = {0, false, count == 0};
    Cursor cur = {0, 0};
    size_t last = 0;
    int64_t done = 0;
    bool ok = true;
    while (count < 0 || done < count) {
        int r = scan_next(I, rx, s, &sc, caps);
        if (r < 0) { ok = false; break; }
        if (r == 0) break;
        buf_append(&b, s->chars + last, caps[0] - last);
        if (use_fn) {
            Value m, res;
            if (!match_make(I, rx, s, caps, &cur, &m)) { ok = false; break; }
            ROOT(I, m);
            ok = call_value(I, repl, 1, &m, NULL, &res);
            UNROOT(I, 1);
            if (!ok) break;
            if (!IS_STR(res)) {
                ok = nya_raise(I, ERR_TYPE, "regex.replace() function must bring back a str, got %s.",
                               value_type_name(res));
                break;
            }
            buf_append(&b, AS_STR(res)->chars, AS_STR(res)->len);
        } else {
            for (size_t i = 0; i < npieces; i++) {
                if (pieces[i].group < 0) {
                    buf_append(&b, pieces[i].lit, pieces[i].len);
                } else {
                    size_t a = caps[2 * pieces[i].group], e = caps[2 * pieces[i].group + 1];
                    if (a != UNSET_CAP && e != UNSET_CAP) buf_append(&b, s->chars + a, e - a);
                }
            }
        }
        last = caps[1];
        done++;
    }
    if (ok) {
        buf_append(&b, s->chars + last, s->len - last);
        *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    }
    buf_free(&b);
    UNROOT(I, 3);
    free(caps);
    free(pieces);
    return ok;
}

/* ---- shared argument handling ----------------------------------------------------------- */

static bool opt_int(Interp *I, const char *fname, const char *pname, Value v, int64_t dflt, int64_t *out) {
    if (v.type == VAL_UNDEF) { *out = dflt; return true; }
    return arg_int(I, fname, pname, v, out);
}

/* ---- module functions ------------------------------------------------------------------- */

FN(m_compile) {
    BIND("regex.compile", 1, "pattern", "flags");
    ObjHandle *h;
    if (!rx_resolve(I, "regex.compile", a[0], a[1], &h)) return false;
    *out = V_OBJ(h);
    return true;
}

static bool find_fn(Interp *I, const char *fname, int mode, int argc, Value *argv, ObjDict *kwargs,
                    Value *out) {
    BIND(fname, 2, "pattern", "text", "flags");
    ObjStr *s;
    if (!arg_str(I, fname, "text", a[1], &s)) return false;
    ObjHandle *rx;
    if (!rx_resolve(I, fname, a[0], a[2], &rx)) return false;
    return do_find(I, rx, s, mode, out);
}
FN(m_match) { return find_fn(I, "regex.match", RX_MATCH, argc, argv, kwargs, out); }
FN(m_full_match) { return find_fn(I, "regex.full_match", RX_FULL, argc, argv, kwargs, out); }
FN(m_search) { return find_fn(I, "regex.search", RX_SEARCH, argc, argv, kwargs, out); }

FN(m_find_all) {
    BIND("regex.find_all", 2, "pattern", "text", "flags");
    ObjStr *s;
    if (!arg_str(I, "regex.find_all", "text", a[1], &s)) return false;
    ObjHandle *rx;
    if (!rx_resolve(I, "regex.find_all", a[0], a[2], &rx)) return false;
    return do_find_all(I, rx, s, out);
}

FN(m_replace) {
    BIND("regex.replace", 3, "pattern", "text", "repl", "count", "flags");
    ObjStr *s;
    if (!arg_str(I, "regex.replace", "text", a[1], &s)) return false;
    int64_t count;
    if (!opt_int(I, "regex.replace", "count", a[3], -1, &count)) return false;
    ObjHandle *rx;
    if (!rx_resolve(I, "regex.replace", a[0], a[4], &rx)) return false;
    ROOT(I, V_OBJ(rx));
    bool ok = do_replace(I, "regex.replace", rx, s, a[2], count, out);
    UNROOT(I, 1);
    return ok;
}

FN(m_split) {
    BIND("regex.split", 2, "pattern", "text", "max", "flags");
    ObjStr *s;
    if (!arg_str(I, "regex.split", "text", a[1], &s)) return false;
    int64_t max;
    if (!opt_int(I, "regex.split", "max", a[2], -1, &max)) return false;
    ObjHandle *rx;
    if (!rx_resolve(I, "regex.split", a[0], a[3], &rx)) return false;
    return do_split(I, rx, s, max, out);
}

FN(m_escape) {
    BIND("regex.escape", 1, "text");
    ObjStr *s;
    if (!arg_str(I, "regex.escape", "text", a[0], &s)) return false;
    Buf b;
    buf_init(&b);
    for (size_t i = 0; i < s->len; i++) {
        unsigned char c = (unsigned char)s->chars[i];
        bool word = c >= 0x80 || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                    (c >= 'A' && c <= 'Z');
        if (!word) buf_append(&b, "\\", 1);
        buf_append(&b, (const char *)&c, 1);
    }
    *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return true;
}

/* ---- Regex methods ---------------------------------------------------------------------- */

#define RX_SELF(fname)                                                          \
    void *d_;                                                                   \
    if (!handle_self(I, self, &REGEX_TYPE, fname, &d_)) return false;           \
    ObjHandle *rx = AS_HANDLE(self)

static bool method_find(Interp *I, const char *fname, int mode, Value self, int argc, Value *argv,
                        ObjDict *kwargs, Value *out) {
    void *d_;
    if (!handle_self(I, self, &REGEX_TYPE, fname, &d_)) return false;
    BIND(fname, 1, "text");
    ObjStr *s;
    if (!arg_str(I, fname, "text", a[0], &s)) return false;
    return do_find(I, AS_HANDLE(self), s, mode, out);
}
FN(r_match) { return method_find(I, "Regex.match", RX_MATCH, self, argc, argv, kwargs, out); }
FN(r_full_match) { return method_find(I, "Regex.full_match", RX_FULL, self, argc, argv, kwargs, out); }
FN(r_search) { return method_find(I, "Regex.search", RX_SEARCH, self, argc, argv, kwargs, out); }

FN(r_find_all) {
    RX_SELF("Regex.find_all");
    BIND("Regex.find_all", 1, "text");
    ObjStr *s;
    if (!arg_str(I, "Regex.find_all", "text", a[0], &s)) return false;
    return do_find_all(I, rx, s, out);
}

FN(r_replace) {
    RX_SELF("Regex.replace");
    BIND("Regex.replace", 2, "text", "repl", "count");
    ObjStr *s;
    if (!arg_str(I, "Regex.replace", "text", a[0], &s)) return false;
    int64_t count;
    if (!opt_int(I, "Regex.replace", "count", a[2], -1, &count)) return false;
    return do_replace(I, "Regex.replace", rx, s, a[1], count, out);
}

FN(r_split) {
    RX_SELF("Regex.split");
    BIND("Regex.split", 1, "text", "max");
    ObjStr *s;
    if (!arg_str(I, "Regex.split", "text", a[0], &s)) return false;
    int64_t max;
    if (!opt_int(I, "Regex.split", "max", a[1], -1, &max)) return false;
    return do_split(I, rx, s, max, out);
}

/* ---- Match methods ---------------------------------------------------------------------- */

#define MATCH_SELF(fname)                                                       \
    void *d_;                                                                   \
    if (!handle_self(I, self, &MATCH_TYPE, fname, &d_)) return false;           \
    MatchData *md = (MatchData *)d_

/* Value of group i (void when it did not take part). */
static bool group_value(Interp *I, const MatchData *md, int i, Value *out) {
    size_t a = md->caps[2 * i], e = md->caps[2 * i + 1];
    if (a == UNSET_CAP || e == UNSET_CAP) { *out = V_VOID; return true; }
    *out = V_OBJ(str_new(I, md->text->chars + a, e - a));
    return true;
}

FN(mt_group) {
    MATCH_SELF("Match.group");
    BIND("Match.group", 0, "n");
    int ng = regex_groups(rx_of(md->rx));
    int64_t idx = 0;
    if (a[0].type != VAL_UNDEF) {
        if (IS_INT(a[0])) {
            idx = a[0].as.i;
            if (idx < 0 || idx > ng) return no_group(I, idx, ng);
        } else if (IS_STR(a[0])) {
            ObjStr *n = AS_STR(a[0]);
            int g = strlen(n->chars) == n->len ? regex_group_index(rx_of(md->rx), n->chars) : -1;
            if (g < 0) return no_group_named(I, n->chars, n->len);
            idx = g;
        } else {
            return nya_raise(I, ERR_TYPE, "Match.group() argument 'n' must be an int or a str, got %s.",
                             value_type_name(a[0]));
        }
    }
    return group_value(I, md, (int)idx, out);
}

FN(mt_groups) {
    MATCH_SELF("Match.groups");
    BIND0("Match.groups");
    int ng = regex_groups(rx_of(md->rx));
    ObjTuple *t = tuple_new(I, ng);
    ROOT(I, V_OBJ(t));
    for (int i = 1; i <= ng; i++) {
        Value v;
        group_value(I, md, i, &v);
        t->items[i - 1] = v;
    }
    UNROOT(I, 1);
    *out = V_OBJ(t);
    return true;
}

FN(mt_named) {
    MATCH_SELF("Match.named");
    BIND0("Match.named");
    int ng = regex_groups(rx_of(md->rx));
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = true;
    for (int i = 1; i <= ng && ok; i++) {
        const char *nm = regex_group_name(rx_of(md->rx), i);
        if (!nm) continue;
        Value k = V_OBJ(str_new(I, nm, strlen(nm)));
        ROOT(I, k);
        Value v;
        group_value(I, md, i, &v);
        ROOT(I, v);
        ok = table_set(I, &d->t, k, v);
        UNROOT(I, 2);
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(d);
    return ok;
}

/* ---- init ------------------------------------------------------------------------------- */

bool mod_regex_init(Interp *I, ObjModule *m) {
    ObjClan *rc = handle_clan_new(I, &REGEX_TYPE);
    if (!native_clan_set(I, "regex.Regex", rc)) return false;
    handle_method_add(I, rc, "match", r_match);
    handle_method_add(I, rc, "full_match", r_full_match);
    handle_method_add(I, rc, "search", r_search);
    handle_method_add(I, rc, "find_all", r_find_all);
    handle_method_add(I, rc, "replace", r_replace);
    handle_method_add(I, rc, "split", r_split);
    ObjClan *mc = handle_clan_new(I, &MATCH_TYPE);
    if (!native_clan_set(I, "regex.Match", mc)) return false;
    handle_method_add(I, mc, "group", mt_group);
    handle_method_add(I, mc, "groups", mt_groups);
    handle_method_add(I, mc, "named", mt_named);
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"compile", "regex.compile", m_compile},     {"match", "regex.match", m_match},
        {"full_match", "regex.full_match", m_full_match}, {"search", "regex.search", m_search},
        {"find_all", "regex.find_all", m_find_all},  {"replace", "regex.replace", m_replace},
        {"split", "regex.split", m_split},           {"escape", "regex.escape", m_escape},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    if (!module_add_value(I, m, "IGNORE_CASE", V_INT(RX_IGNORE_CASE))) return false;
    if (!module_add_value(I, m, "MULTILINE", V_INT(RX_MULTILINE))) return false;
    if (!module_add_value(I, m, "DOTALL", V_INT(RX_DOTALL))) return false;
    return module_add_value(I, m, "RegexError", V_OBJ(I->error_clans[ERR_REGEX]));
}
