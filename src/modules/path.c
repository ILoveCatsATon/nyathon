/* Built-in module `path`: text-only path handling. Nothing here touches the disk
 * except `absolute`/`relative`, which ask the platform for the current folder.
 * On Windows both `/` and `\` separate components and every path this module returns uses `\`.
 * A path is split into a root (`C:\`, `C:`, `\`, `\\server\share\`, or `/`) and components. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "table.h"
#include "types.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

#if NYA_WINDOWS
#define SEP_CHAR '\\'
#define SEP_TEXT "\\"
static bool is_sep(char c) { return c == '/' || c == '\\'; }
#else
#define SEP_CHAR '/'
#define SEP_TEXT "/"
static bool is_sep(char c) { return c == '/'; }
#endif

typedef struct {
    size_t len;     /* bytes of the root in the source text */
    bool absolute;  /* names one place on its own */
    bool rooted;    /* root ends with a separator (nothing can be above it) */
    bool unc;
} Root;

static Root scan_root(const char *s, size_t n) {
    Root r = {0, false, false, false};
#if NYA_WINDOWS
    if (n >= 2 && isalpha((unsigned char)s[0]) && s[1] == ':') {
        if (n >= 3 && is_sep(s[2])) {
            r.len = 3;
            r.absolute = r.rooted = true;
        } else {
            r.len = 2;
        }
        return r;
    }
    if (n >= 2 && is_sep(s[0]) && is_sep(s[1]) && (n == 2 || !is_sep(s[2]))) {
        size_t i = 2;
        while (i < n && !is_sep(s[i])) i++;
        size_t server = i - 2;
        if (server > 0 && i < n) {
            size_t k = i + 1, share_start = k;
            while (k < n && !is_sep(s[k])) k++;
            if (k > share_start) {
                r.len = (k < n) ? k + 1 : k;
                r.absolute = r.rooted = r.unc = true;
                return r;
            }
        }
    }
    if (n >= 1 && is_sep(s[0])) {
        r.len = 1;
        r.rooted = true;
        return r;
    }
#else
    if (n >= 1 && s[0] == '/') {
        r.len = 1;
        r.absolute = r.rooted = true;
    }
#endif
    return r;
}

/* The root as it is written in results: native separators, UNC always ends with one. */
static void append_root(Buf *b, const char *s, Root r) {
    for (size_t i = 0; i < r.len; i++) {
        char c = s[i];
        buf_append(b, is_sep(c) ? SEP_TEXT : &c, 1);
    }
    if (r.unc && (r.len == 0 || !is_sep(s[r.len - 1]))) buf_append(b, SEP_TEXT, 1);
}

typedef struct {
    const char *p;
    size_t n;
} Comp;

/* Components after the root (empty ones skipped; `.` skipped when drop_dot). malloc'd. */
static Comp *comps_of(const char *s, size_t n, size_t from, bool drop_dot, size_t *count) {
    Comp *c = malloc((n / 2 + 2) * sizeof *c);
    if (!c) buf_oom();
    size_t k = 0, i = from;
    while (i < n) {
        while (i < n && is_sep(s[i])) i++;
        size_t st = i;
        while (i < n && !is_sep(s[i])) i++;
        if (i > st && !(drop_dot && i - st == 1 && s[st] == '.')) {
            c[k].p = s + st;
            c[k].n = i - st;
            k++;
        }
    }
    *count = k;
    return c;
}

/* Result text -> str; on Windows every `/` becomes `\`. */
static bool finish(Interp *I, Buf *b, Value *out) {
#if NYA_WINDOWS
    for (size_t i = 0; i < b->len; i++)
        if (b->data[i] == '/') b->data[i] = '\\';
#endif
    ObjStr *r = str_new(I, b->data ? b->data : "", b->len);
    buf_free(b);
    *out = V_OBJ(r);
    return true;
}

static bool same_text(const char *a, size_t an, const char *b, size_t bn) {
    if (an != bn) return false;
#if NYA_WINDOWS
    for (size_t i = 0; i < an; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
#else
    return memcmp(a, b, an) == 0;
#endif
}

/* dirname/basename cut: head = s[0, head_end), tail = s[tail_start, n). */
static void split_at(const char *s, size_t n, size_t *head_end, size_t *tail_start) {
    Root r = scan_root(s, n);
    size_t i = n;
    while (i > r.len && !is_sep(s[i - 1])) i--;
    *tail_start = i;
    if (i == r.len) {
        *head_end = r.len;
        return;
    }
    size_t h = i;
    while (h > r.len && is_sep(s[h - 1])) h--;
    *head_end = h;
}

static size_t ext_index(const char *name, size_t n) {
    size_t i = n;
    while (i > 0 && name[i - 1] != '.') i--;
    if (i == 0) return n;
    i--; /* index of the last dot */
    return (i > 0 && i < n - 1) ? i : n;
}

/* Argument checks shared by the one-path functions. */
static bool one_path(Interp *I, const char *fq, int argc, Value *argv, ObjDict *kwargs,
                     Value *arg, ObjStr **s) {
    BIND(fq, 1, "p");
    if (!arg_str(I, fq, "p", a[0], s)) return false;
    *arg = a[0];
    return true;
}

FN(p_join) {
    if (kwargs && kwargs->t.live > 0) {
        for (int i = 0; i < kwargs->t.count; i++) {
            if (kwargs->t.entries[i].deleted) continue;
            Value k = kwargs->t.entries[i].key;
            return nya_raise(I, ERR_TYPE, "path.join() got an unexpected argument '%s'.",
                             IS_STR(k) ? AS_STR(k)->chars : "?");
        }
    }
    Buf r;
    buf_init(&r);
    for (int i = 0; i < argc; i++) {
        ObjStr *ps;
        if (!arg_str(I, "path.join", "parts", argv[i], &ps)) {
            buf_free(&r);
            return false;
        }
        const char *p = ps->chars;
        size_t n = ps->len;
        Root pr = scan_root(p, n);
        bool restart = pr.absolute;
        size_t skip = 0;
#if NYA_WINDOWS
        bool has_drive = n >= 2 && isalpha((unsigned char)p[0]) && p[1] == ':';
        bool r_drive = r.len >= 2 && isalpha((unsigned char)r.data[0]) && r.data[1] == ':';
        if (!restart && has_drive) {
            if (r_drive && same_text(r.data, 2, p, 2)) skip = 2;
            else restart = true;
        } else if (!restart && pr.rooted) { /* `\x`: keeps the current drive */
            if (r_drive) r.len = 2;
            else restart = true;
        }
#endif
        if (restart) r.len = 0;
        else if (r.len > 0 && !is_sep(r.data[r.len - 1]) && !(NYA_WINDOWS && r.data[r.len - 1] == ':'))
            buf_append(&r, SEP_TEXT, 1);
        buf_append(&r, p + skip, n - skip);
    }
    return finish(I, &r, out);
}

FN(p_split) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.split", argc, argv, kwargs, &arg, &s)) return false;
    ROOT(I, arg);
    size_t he, ts;
    split_at(s->chars, s->len, &he, &ts);
    ObjTuple *t = tuple_new(I, 2);
    ROOT(I, V_OBJ(t));
    Value hv = V_VOID, tv = V_VOID;
    Buf b;
    buf_init(&b);
    buf_append(&b, s->chars, he);
    bool ok = finish(I, &b, &hv);
    t->items[0] = hv;
    buf_init(&b);
    buf_append(&b, s->chars + ts, s->len - ts);
    ok = ok && finish(I, &b, &tv);
    t->items[1] = tv;
    UNROOT(I, 2);
    *out = V_OBJ(t);
    return ok;
}

FN(p_dirname) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.dirname", argc, argv, kwargs, &arg, &s)) return false;
    size_t he, ts;
    split_at(s->chars, s->len, &he, &ts);
    Buf b;
    buf_init(&b);
    buf_append(&b, s->chars, he);
    return finish(I, &b, out);
}

FN(p_basename) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.basename", argc, argv, kwargs, &arg, &s)) return false;
    size_t he, ts;
    split_at(s->chars, s->len, &he, &ts);
    Buf b;
    buf_init(&b);
    buf_append(&b, s->chars + ts, s->len - ts);
    return finish(I, &b, out);
}

FN(p_stem) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.stem", argc, argv, kwargs, &arg, &s)) return false;
    size_t he, ts;
    split_at(s->chars, s->len, &he, &ts);
    size_t e = ext_index(s->chars + ts, s->len - ts);
    Buf b;
    buf_init(&b);
    buf_append(&b, s->chars + ts, e);
    return finish(I, &b, out);
}

FN(p_extension) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.extension", argc, argv, kwargs, &arg, &s)) return false;
    size_t he, ts;
    split_at(s->chars, s->len, &he, &ts);
    size_t e = ext_index(s->chars + ts, s->len - ts);
    Buf b;
    buf_init(&b);
    buf_append(&b, s->chars + ts + e, s->len - ts - e);
    return finish(I, &b, out);
}

FN(p_with_extension) {
    BIND("path.with_extension", 2, "p", "ext");
    ObjStr *s, *ext;
    if (!arg_str(I, "path.with_extension", "p", a[0], &s) ||
        !arg_str(I, "path.with_extension", "ext", a[1], &ext))
        return false;
    for (size_t i = 0; i < ext->len; i++)
        if (is_sep(ext->chars[i]))
            return nya_raise(I, ERR_VALUE,
                             "path.with_extension() extension '%s' can't contain a separator.",
                             ext->chars);
    if (ext->len == 1 && ext->chars[0] == '.')
        return nya_raise(I, ERR_VALUE,
                         "path.with_extension() extension '.' needs a name after the dot.");
    size_t he, ts;
    split_at(s->chars, s->len, &he, &ts);
    const char *name = s->chars + ts;
    size_t nn = s->len - ts;
    if (nn == 0 || (nn == 1 && name[0] == '.') || (nn == 2 && name[0] == '.' && name[1] == '.'))
        return nya_raise(I, ERR_VALUE,
                         "path.with_extension() can't change the extension of '%s' (it has no "
                         "file name).",
                         s->chars);
    size_t e = ext_index(name, nn);
    Buf b;
    buf_init(&b);
    buf_append(&b, s->chars, ts + e);
    if (ext->len > 0) {
        if (ext->chars[0] != '.') buf_append(&b, ".", 1);
        buf_append(&b, ext->chars, ext->len);
    }
    return finish(I, &b, out);
}

/* Lexical normalisation of s[0,n) into b (native separators). */
static void normalize_into(Buf *b, const char *s, size_t n) {
    Root r = scan_root(s, n);
    size_t nc;
    Comp *c = comps_of(s, n, r.len, true, &nc);
    size_t keep = 0;
    for (size_t i = 0; i < nc; i++) {
        if (c[i].n == 2 && c[i].p[0] == '.' && c[i].p[1] == '.') {
            if (keep > 0 && !(c[keep - 1].n == 2 && c[keep - 1].p[0] == '.' &&
                              c[keep - 1].p[1] == '.')) {
                keep--;
                continue;
            }
            if (r.rooted) continue; /* nothing is above the root */
        }
        c[keep++] = c[i];
    }
    append_root(b, s, r);
    for (size_t i = 0; i < keep; i++) {
        if (i > 0) buf_append(b, SEP_TEXT, 1);
        buf_append(b, c[i].p, c[i].n);
    }
    if (b->len == 0) buf_append(b, ".", 1);
    free(c);
}

FN(p_normalize) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.normalize", argc, argv, kwargs, &arg, &s)) return false;
    Buf b;
    buf_init(&b);
    normalize_into(&b, s->chars, s->len);
    return finish(I, &b, out);
}

FN(p_is_absolute) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.is_absolute", argc, argv, kwargs, &arg, &s)) return false;
    *out = V_BOOL(scan_root(s->chars, s->len).absolute);
    return true;
}

/* Absolute and normalised form of `text` into b. */
static bool absolute_into(Interp *I, Buf *b, const char *text, size_t len) {
    char *tmp = malloc(len + 2);
    if (!tmp) buf_oom();
    if (len == 0) {
        tmp[0] = '.';
        len = 1;
    } else {
        memcpy(tmp, text, len);
    }
    tmp[len] = 0;
    char *abs = plat_abs_path(tmp);
    free(tmp);
    if (!abs) return nya_raise(I, ERR_FILE, "Can't find out the absolute form of '%s'.", text);
    normalize_into(b, abs, strlen(abs));
    free(abs);
    return true;
}

FN(p_absolute) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.absolute", argc, argv, kwargs, &arg, &s)) return false;
    Buf b;
    buf_init(&b);
    if (!absolute_into(I, &b, s->chars, s->len)) {
        buf_free(&b);
        return false;
    }
    return finish(I, &b, out);
}

FN(p_parts) {
    Value arg;
    ObjStr *s;
    if (!one_path(I, "path.parts", argc, argv, kwargs, &arg, &s)) return false;
    ROOT(I, arg);
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    Root r = scan_root(s->chars, s->len);
    bool ok = true;
    if (r.len > 0) {
        Buf b;
        buf_init(&b);
        append_root(&b, s->chars, r);
        Value v;
        ok = finish(I, &b, &v);
        list_push(I, l, v);
    }
    size_t nc;
    Comp *c = comps_of(s->chars, s->len, r.len, true, &nc);
    for (size_t i = 0; ok && i < nc; i++) {
        ObjStr *piece = str_new(I, c[i].p, c[i].n);
        list_push(I, l, V_OBJ(piece));
    }
    free(c);
    UNROOT(I, 2);
    *out = V_OBJ(l);
    return ok;
}

FN(p_relative) {
    BIND("path.relative", 1, "p", "start");
    ObjStr *s, *st = NULL;
    if (!arg_str(I, "path.relative", "p", a[0], &s)) return false;
    bool have_start = !IS_UNDEF(a[1]) && !IS_VOID(a[1]);
    if (have_start && !arg_str(I, "path.relative", "start", a[1], &st)) return false;
    Buf pb, sb;
    buf_init(&pb);
    buf_init(&sb);
    bool ok = absolute_into(I, &pb, s->chars, s->len) &&
              absolute_into(I, &sb, st ? st->chars : ".", st ? st->len : 1);
    if (!ok) {
        buf_free(&pb);
        buf_free(&sb);
        return false;
    }
    Root pr = scan_root(pb.data, pb.len), sr = scan_root(sb.data, sb.len);
    if (!same_text(pb.data, pr.len, sb.data, sr.len)) {
        /* the default start is shown as the absolute folder it stands for */
        bool r = nya_raise(I, ERR_VALUE,
                           "path.relative() can't relate '%s' to '%s' (different drives).",
                           s->chars, st ? st->chars : sb.data);
        buf_free(&pb);
        buf_free(&sb);
        return r;
    }
    size_t np, ns;
    Comp *pc = comps_of(pb.data, pb.len, pr.len, true, &np);
    Comp *sc = comps_of(sb.data, sb.len, sr.len, true, &ns);
    size_t common = 0;
    while (common < np && common < ns && same_text(pc[common].p, pc[common].n, sc[common].p,
                                                    sc[common].n))
        common++;
    Buf b;
    buf_init(&b);
    size_t pieces = 0;
    for (size_t i = common; i < ns; i++) {
        if (pieces++) buf_append(&b, SEP_TEXT, 1);
        buf_append(&b, "..", 2);
    }
    for (size_t i = common; i < np; i++) {
        if (pieces++) buf_append(&b, SEP_TEXT, 1);
        buf_append(&b, pc[i].p, pc[i].n);
    }
    if (pieces == 0) buf_append(&b, ".", 1);
    free(pc);
    free(sc);
    buf_free(&pb);
    buf_free(&sb);
    return finish(I, &b, out);
}

bool mod_path_init(Interp *I, ObjModule *m) {
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"join", "path.join", p_join},
        {"split", "path.split", p_split},
        {"dirname", "path.dirname", p_dirname},
        {"basename", "path.basename", p_basename},
        {"stem", "path.stem", p_stem},
        {"extension", "path.extension", p_extension},
        {"with_extension", "path.with_extension", p_with_extension},
        {"normalize", "path.normalize", p_normalize},
        {"is_absolute", "path.is_absolute", p_is_absolute},
        {"absolute", "path.absolute", p_absolute},
        {"parts", "path.parts", p_parts},
        {"relative", "path.relative", p_relative},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    ObjStr *sep = str_new(I, SEP_TEXT, 1);
    return module_add_value(I, m, "sep", V_OBJ(sep));
}
