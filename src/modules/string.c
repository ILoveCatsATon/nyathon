/* Built-in module `string`. Every function except join, truncate and format
 * checks that its first argument `s` is a str and then calls the str method native with
 * self = s and the other arguments unchanged, so later-argument errors name the method
 * (`split()`), and parameter names are the method's. */
#include <string.h>

#include "buf.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "table.h"
#include "types.h"
#include "ustr.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* The str method native `name` (registered by str_methods_init); a missing one is a bug. */
static ObjNative *str_method(Interp *I, const char *name) {
    ObjStr *k = str_intern(I, name, strlen(name));
    Value v;
    bool found;
    bool ok = table_get(I, &I->type_clans[TY_STR]->methods, V_OBJ(k), &v, &found);
    NYA_ASSERT(ok && found && IS_NATIVE(v));
    return AS_NATIVE(v);
}

static bool forward(Interp *I, const char *fq, const char *method, Value self, int argc,
                    Value *argv, ObjDict *kwargs, Value *out) {
    ObjNative *nat = str_method(I, method);
    (void)fq;
    return nat->fn(I, self, argc, argv, kwargs, out);
}

/* string.NAME(s, ...) = s.NAME(...) */
static bool wrapped(Interp *I, const char *fq, const char *method, int argc, Value *argv,
                    ObjDict *kwargs, Value *out) {
    if (kwargs && kwargs->t.live > 0) {
        /* `s=` by keyword (with or without a positional s): the receiver goes by position only. */
        ObjStr *sk = str_intern(I, "s", 1);
        bool found;
        if (!table_get(I, &kwargs->t, V_OBJ(sk), NULL, &found)) return false;
        if (found)
            return nya_raise(I, ERR_TYPE,
                             "%s() takes 's' by position, like %s(\"abc\").", fq, fq);
    }
    if (argc < 1) return nya_raise(I, ERR_TYPE, "%s() is missing argument 's'.", fq);
    ObjStr *s;
    if (!arg_str(I, fq, "s", argv[0], &s)) return false;
    return forward(I, fq, method, argv[0], argc - 1, argv + 1, kwargs, out);
}

#define WRAP(cname, method)                                                                      \
    FN(cname) { return wrapped(I, "string." method, method, argc, argv, kwargs, out); }

WRAP(s_upper, "upper")
WRAP(s_lower, "lower")
WRAP(s_title, "title")
WRAP(s_capitalize, "capitalize")
WRAP(s_swapcase, "swapcase")
WRAP(s_trim, "trim")
WRAP(s_trim_start, "trim_start")
WRAP(s_trim_end, "trim_end")
WRAP(s_split, "split")
WRAP(s_lines, "lines")
WRAP(s_replace, "replace")
WRAP(s_find, "find")
WRAP(s_rfind, "rfind")
WRAP(s_count, "count")
WRAP(s_contains, "contains")
WRAP(s_starts_with, "starts_with")
WRAP(s_ends_with, "ends_with")
WRAP(s_is_digit, "is_digit")
WRAP(s_is_alpha, "is_alpha")
WRAP(s_is_alnum, "is_alnum")
WRAP(s_is_space, "is_space")
WRAP(s_is_upper, "is_upper")
WRAP(s_is_lower, "is_lower")
WRAP(s_pad_left, "pad_left")
WRAP(s_pad_right, "pad_right")
WRAP(s_center, "center")
WRAP(s_repeat, "repeat")
WRAP(s_reverse, "reverse")

/* join(items, sep) = sep.join(items) */
FN(s_join) {
    BIND("string.join", 2, "items", "sep");
    ObjStr *sep;
    if (!arg_str(I, "string.join", "sep", a[1], &sep)) return false;
    return forward(I, "string.join", "join", a[1], 1, &a[0], NULL, out);
}

/* format(template, values) = template.format(values) */
FN(s_format) {
    BIND("string.format", 2, "template", "values");
    ObjStr *t;
    if (!arg_str(I, "string.format", "template", a[0], &t)) return false;
    return forward(I, "string.format", "format", a[0], 1, &a[1], NULL, out);
}

/* truncate(s, width, suffix="..."): at most `width` code points, the cut text ends in suffix. */
FN(s_truncate) {
    BIND("string.truncate", 2, "s", "width", "suffix");
    ObjStr *s, *suffix = NULL;
    int64_t width;
    if (!arg_str(I, "string.truncate", "s", a[0], &s) ||
        !arg_int(I, "string.truncate", "width", a[1], &width))
        return false;
    if (!IS_UNDEF(a[2]) && !arg_str(I, "string.truncate", "suffix", a[2], &suffix)) return false;
    int64_t nsuf = suffix ? (int64_t)suffix->ncp : 3;
    if (width >= 0 && (int64_t)s->ncp <= width) {
        *out = a[0];
        return true;
    }
    if (width < nsuf) {
        Buf b;
        buf_init(&b);
        if (suffix) {
            if (!value_repr(I, a[2], &b)) {
                buf_free(&b);
                return false;
            }
        } else {
            buf_append(&b, "\"...\"", 5);
        }
        buf_append(&b, "", 1);
        nya_raise(I, ERR_VALUE, "string.truncate() width %lld is shorter than the suffix %s.",
                  (long long)width, b.data);
        buf_free(&b);
        return false;
    }
    size_t cut = utf8_offset(s->chars, s->len, s->ascii, (size_t)(width - nsuf));
    Buf b;
    buf_init(&b);
    buf_append(&b, s->chars, cut);
    if (suffix) buf_append(&b, suffix->chars, suffix->len);
    else buf_append(&b, "...", 3);
    ObjStr *r = str_new(I, b.data ? b.data : "", b.len);
    buf_free(&b);
    *out = V_OBJ(r);
    return true;
}

bool mod_string_init(Interp *I, ObjModule *m) {
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"upper", "string.upper", s_upper}, {"lower", "string.lower", s_lower},
        {"title", "string.title", s_title}, {"capitalize", "string.capitalize", s_capitalize},
        {"swapcase", "string.swapcase", s_swapcase}, {"trim", "string.trim", s_trim},
        {"trim_start", "string.trim_start", s_trim_start},
        {"trim_end", "string.trim_end", s_trim_end}, {"split", "string.split", s_split},
        {"lines", "string.lines", s_lines}, {"join", "string.join", s_join},
        {"replace", "string.replace", s_replace}, {"find", "string.find", s_find},
        {"rfind", "string.rfind", s_rfind}, {"count", "string.count", s_count},
        {"contains", "string.contains", s_contains},
        {"starts_with", "string.starts_with", s_starts_with},
        {"ends_with", "string.ends_with", s_ends_with},
        {"is_digit", "string.is_digit", s_is_digit}, {"is_alpha", "string.is_alpha", s_is_alpha},
        {"is_alnum", "string.is_alnum", s_is_alnum}, {"is_space", "string.is_space", s_is_space},
        {"is_upper", "string.is_upper", s_is_upper}, {"is_lower", "string.is_lower", s_is_lower},
        {"pad_left", "string.pad_left", s_pad_left}, {"pad_right", "string.pad_right", s_pad_right},
        {"center", "string.center", s_center}, {"repeat", "string.repeat", s_repeat},
        {"reverse", "string.reverse", s_reverse}, {"truncate", "string.truncate", s_truncate},
        {"format", "string.format", s_format},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    static const struct {
        const char *name, *text;
    } consts[] = {
        {"letters", "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"},
        {"digits", "0123456789"},
        {"punctuation", "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"},
        {"whitespace", " \t\n\r\x0b\x0c"},
    };
    for (size_t i = 0; i < sizeof consts / sizeof consts[0]; i++) {
        ObjStr *v = str_new(I, consts[i].text, strlen(consts[i].text));
        if (!module_add_value(I, m, consts[i].name, V_OBJ(v))) return false;
    }
    return true;
}
