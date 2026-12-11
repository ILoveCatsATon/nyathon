/* Built-in module `json`. parse/stringify work on str; read/write go
 * through filesystem.read_text/write_text (so BOM skipping, newline handling and FileError texts
 * are the filesystem module's). Nesting is limited to JSON_MAX_DEPTH both ways, so the recursion
 * here is bounded (the 1 MB generator stack is safe); stack_low is still checked per level. */
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "call.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "table.h"
#include "ustr.h"

#define JSON_MAX_DEPTH 200

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* Raises a JSONError and sets its `line` and `column` attributes (void when line < 0). */
static bool json_fail(Interp *I, int line, int col, const char *fmt, ...) {
    char msg[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (line >= 0) {
        size_t n = strlen(msg);
        snprintf(msg + n, sizeof msg - n, " (line %d, column %d).", line, col);
    }
    nya_raise(I, ERR_JSON, "%s", msg);
    if (I->has_error && IS_INSTANCE(I->error)) {
        ObjInstance *inst = AS_INSTANCE(I->error);
        ObjStr *kl = str_intern(I, "line", 4), *kc = str_intern(I, "column", 6);
        table_set(I, &inst->fields, V_OBJ(kl), line >= 0 ? V_INT(line) : V_VOID);
        table_set(I, &inst->fields, V_OBJ(kc), line >= 0 ? V_INT(col) : V_VOID);
    }
    return false;
}

/* ================= parse ================= */

typedef struct {
    Interp *I;
    const char *s;
    size_t len, pos;
} Parser;

/* Raises at byte offset `at`; line = 1 + newlines before it, column = code points since the last. */
static bool perr(Parser *P, size_t at, const char *fmt, ...) {
    int line = 1;
    size_t ls = 0;
    for (size_t i = 0; i < at && i < P->len; i++)
        if (P->s[i] == '\n') {
            line++;
            ls = i + 1;
        }
    int col = (int)utf8_count(P->s + ls, (at > P->len ? P->len : at) - ls, NULL) + 1;
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    return json_fail(P->I, line, col, "%s", msg);
}

static bool unexpected(Parser *P, size_t at) {
    if (at >= P->len) return perr(P, P->len, "Unexpected end of JSON text");
    unsigned char c = (unsigned char)P->s[at];
    char shown[24];
    if (c == '\n') strcpy(shown, "\\n");
    else if (c == '\r') strcpy(shown, "\\r");
    else if (c == '\t') strcpy(shown, "\\t");
    else if (c < 0x20 || c == 0x7f) snprintf(shown, sizeof shown, "\\x%02x", c);
    else if (c < 0x80) {
        shown[0] = (char)c;
        shown[1] = 0;
    } else {
        size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        if (at + n <= P->len && utf8_valid(P->s + at, n)) {
            memcpy(shown, P->s + at, n);
            shown[n] = 0;
        } else {
            snprintf(shown, sizeof shown, "\\x%02x", c);
        }
    }
    return perr(P, at, "Unexpected character '%s'", shown);
}

static void skip_ws(Parser *P) {
    while (P->pos < P->len) {
        char c = P->s[P->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') P->pos++;
        else break;
    }
}

static int hex4(const char *p) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}

/* P->pos is at the opening quote. On success *out is an unrooted str. */
static bool parse_string(Parser *P, ObjStr **out) {
    Buf b;
    buf_init(&b);
    size_t start = P->pos++;
    (void)start;
    for (;;) {
        if (P->pos >= P->len) {
            buf_free(&b);
            return perr(P, P->len, "Unexpected end of JSON text");
        }
        unsigned char c = (unsigned char)P->s[P->pos];
        if (c == '"') {
            P->pos++;
            break;
        }
        if (c < 0x20) {
            buf_free(&b);
            return perr(P, P->pos, "Control character in a string");
        }
        if (c != '\\') {
            buf_append(&b, (const char *)&c, 1);
            P->pos++;
            continue;
        }
        size_t esc = P->pos;
        if (esc + 1 >= P->len) {
            buf_free(&b);
            return perr(P, P->len, "Unexpected end of JSON text");
        }
        char e = P->s[esc + 1];
        const char *simple = NULL;
        switch (e) {
        case '"': simple = "\""; break;
        case '\\': simple = "\\"; break;
        case '/': simple = "/"; break;
        case 'b': simple = "\b"; break;
        case 'f': simple = "\f"; break;
        case 'n': simple = "\n"; break;
        case 'r': simple = "\r"; break;
        case 't': simple = "\t"; break;
        default: break;
        }
        if (simple) {
            buf_append(&b, simple, 1);
            P->pos += 2;
            continue;
        }
        if (e != 'u') {
            buf_free(&b);
            /* show the escaped character whole (it may be multi-byte) */
            unsigned char lead = (unsigned char)e;
            size_t n = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            if (esc + 1 + n > P->len || !utf8_valid(P->s + esc + 1, n)) n = 1;
            if (lead < 0x20) return perr(P, esc, "Invalid escape '\\x%02x' in a string", lead);
            return perr(P, esc, "Invalid escape '\\%.*s' in a string", (int)n, P->s + esc + 1);
        }
        if (esc + 6 > P->len || hex4(P->s + esc + 2) < 0) {
            buf_free(&b);
            return perr(P, esc, "Invalid \\u escape");
        }
        uint32_t cp = (uint32_t)hex4(P->s + esc + 2);
        P->pos = esc + 6;
        if (cp >= 0xD800 && cp <= 0xDBFF) { /* needs a trailing low surrogate */
            int lo = P->pos + 6 <= P->len && P->s[P->pos] == '\\' && P->s[P->pos + 1] == 'u'
                         ? hex4(P->s + P->pos + 2) : -1;
            if (lo < 0xDC00 || lo > 0xDFFF) {
                buf_free(&b);
                return perr(P, esc, "Invalid \\u escape");
            }
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint32_t)lo - 0xDC00);
            P->pos += 6;
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            buf_free(&b);
            return perr(P, esc, "Invalid \\u escape");
        }
        char enc[4];
        int n = utf8_encode(cp, enc);
        buf_append(&b, enc, (size_t)n);
    }
    *out = str_new(P->I, b.data ? b.data : "", b.len);
    buf_free(&b);
    return true;
}

static bool parse_number(Parser *P, Value *out) {
    size_t start = P->pos, p = start;
    const char *s = P->s;
    size_t len = P->len;
    if (p < len && s[p] == '-') p++;
    if (p >= len || s[p] < '0' || s[p] > '9') return unexpected(P, p);
    if (s[p] == '0') {
        p++;
        if (p < len && s[p] >= '0' && s[p] <= '9')
            return perr(P, start, "Leading zeros aren't allowed in numbers");
    } else {
        while (p < len && s[p] >= '0' && s[p] <= '9') p++;
    }
    bool is_float = false;
    if (p < len && s[p] == '.') {
        p++;
        if (p >= len || s[p] < '0' || s[p] > '9') return unexpected(P, p);
        while (p < len && s[p] >= '0' && s[p] <= '9') p++;
        is_float = true;
    }
    if (p < len && (s[p] == 'e' || s[p] == 'E')) {
        p++;
        if (p < len && (s[p] == '+' || s[p] == '-')) p++;
        if (p >= len || s[p] < '0' || s[p] > '9') return unexpected(P, p);
        while (p < len && s[p] >= '0' && s[p] <= '9') p++;
        is_float = true;
    }
    char tmp[512];
    size_t n = p - start;
    char *text = n < sizeof tmp ? tmp : malloc(n + 1);
    if (!text) buf_oom();
    memcpy(text, s + start, n);
    text[n] = 0;
    bool ok = true;
    if (is_float) {
        double d = strtod(text, NULL);
        if (isinf(d)) ok = perr(P, start, "Number %.60s is too big", text);
        else *out = V_FLOAT(d);
    } else {
        errno = 0;
        long long v = strtoll(text, NULL, 10);
        if (errno == ERANGE) ok = perr(P, start, "Whole number %.60s is too big", text);
        else *out = V_INT((int64_t)v);
    }
    if (text != tmp) free(text);
    P->pos = p;
    return ok;
}

static bool parse_value(Parser *P, int depth, Value *out);

static bool parse_literal(Parser *P, const char *word, Value v, Value *out) {
    size_t n = strlen(word);
    for (size_t i = 0; i < n; i++)
        if (P->pos + i >= P->len || P->s[P->pos + i] != word[i]) return unexpected(P, P->pos + i);
    P->pos += n;
    *out = v;
    return true;
}

static bool parse_array(Parser *P, int depth, Value *out) {
    Interp *I = P->I;
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    P->pos++; /* [ */
    bool ok = true;
    skip_ws(P);
    if (P->pos < P->len && P->s[P->pos] == ']') {
        P->pos++;
    } else {
        for (;;) {
            Value v;
            if (!(ok = parse_value(P, depth, &v))) break;
            list_push(I, l, v); /* roots v and l while it grows */
            skip_ws(P);
            if (P->pos >= P->len) {
                ok = unexpected(P, P->pos);
                break;
            }
            if (P->s[P->pos] == ',') {
                P->pos++;
                continue;
            }
            if (P->s[P->pos] == ']') {
                P->pos++;
                break;
            }
            ok = perr(P, P->pos, "Expected ',' or ']' in an array");
            break;
        }
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(l);
    return ok;
}

static bool parse_object(Parser *P, int depth, Value *out) {
    Interp *I = P->I;
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    P->pos++; /* { */
    bool ok = true;
    skip_ws(P);
    if (P->pos < P->len && P->s[P->pos] == '}') {
        P->pos++;
    } else {
        for (;;) {
            skip_ws(P);
            if (P->pos >= P->len) {
                ok = unexpected(P, P->pos);
                break;
            }
            if (P->s[P->pos] != '"') {
                ok = perr(P, P->pos, "Object keys must be strings");
                break;
            }
            ObjStr *key;
            if (!(ok = parse_string(P, &key))) break;
            ROOT(I, V_OBJ(key));
            skip_ws(P);
            if (P->pos >= P->len) {
                ok = unexpected(P, P->pos);
            } else if (P->s[P->pos] != ':') {
                ok = perr(P, P->pos, "Expected ':' after an object key");
            } else {
                P->pos++;
                Value v;
                if ((ok = parse_value(P, depth, &v))) {
                    ROOT(I, v);
                    ok = table_set(I, &d->t, V_OBJ(key), v);
                    UNROOT(I, 1);
                }
            }
            UNROOT(I, 1);
            if (!ok) break;
            skip_ws(P);
            if (P->pos >= P->len) {
                ok = unexpected(P, P->pos);
                break;
            }
            if (P->s[P->pos] == ',') {
                P->pos++;
                continue;
            }
            if (P->s[P->pos] == '}') {
                P->pos++;
                break;
            }
            ok = perr(P, P->pos, "Expected ',' or '}' in an object");
            break;
        }
    }
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(d);
    return ok;
}

/* depth = nesting level of the enclosing container (0 at the top). */
static bool parse_value(Parser *P, int depth, Value *out) {
    skip_ws(P);
    if (P->pos >= P->len) return unexpected(P, P->pos);
    char c = P->s[P->pos];
    switch (c) {
    case '{':
    case '[':
        if (depth + 1 > JSON_MAX_DEPTH)
            return perr(P, P->pos, "JSON is nested too deeply (more than %d levels)", JSON_MAX_DEPTH);
        if (stack_low(P->I)) return recursion_error(P->I);
        return c == '[' ? parse_array(P, depth + 1, out) : parse_object(P, depth + 1, out);
    case '"': {
        ObjStr *s;
        if (!parse_string(P, &s)) return false;
        *out = V_OBJ(s);
        return true;
    }
    case 't': return parse_literal(P, "true", V_BOOL(true), out);
    case 'f': return parse_literal(P, "false", V_BOOL(false), out);
    case 'n': return parse_literal(P, "null", V_VOID, out);
    default:
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(P, out);
        return unexpected(P, P->pos);
    }
}

static bool parse_text(Interp *I, ObjStr *text, Value *out) {
    Parser P = {I, text->chars, text->len, 0};
    ROOT(I, V_OBJ(text));
    Value v = V_VOID;
    bool ok = parse_value(&P, 0, &v);
    if (ok) {
        skip_ws(&P);
        if (P.pos < P.len) ok = perr(&P, P.pos, "Extra data after the JSON value");
    }
    UNROOT(I, 1);
    if (ok) *out = v;
    return ok;
}

FN(j_parse) {
    BIND("json.parse", 1, "text");
    ObjStr *t;
    if (!arg_str(I, "json.parse", "text", a[0], &t)) return false;
    return parse_text(I, t, out);
}

/* ================= stringify ================= */

typedef struct {
    Interp *I;
    Buf out;
    int indent; /* -1 = compact */
    bool sort;
    int depth;
    Obj *stack[JSON_MAX_DEPTH];
} Writer;

static void newline(Writer *W, int level) {
    buf_append(&W->out, "\n", 1);
    for (int i = 0; i < level * W->indent; i++) buf_append(&W->out, " ", 1);
}

static void write_str(Writer *W, const ObjStr *s) {
    static const char hex[] = "0123456789abcdef";
    buf_append(&W->out, "\"", 1);
    size_t run = 0;
    for (size_t i = 0; i <= s->len; i++) {
        unsigned char c = i < s->len ? (unsigned char)s->chars[i] : 0;
        bool special = i == s->len || c < 0x20 || c == '"' || c == '\\';
        if (!special) continue;
        if (i > run) buf_append(&W->out, s->chars + run, i - run);
        run = i + 1;
        if (i == s->len) break;
        switch (c) {
        case '"': buf_append(&W->out, "\\\"", 2); break;
        case '\\': buf_append(&W->out, "\\\\", 2); break;
        case '\n': buf_append(&W->out, "\\n", 2); break;
        case '\r': buf_append(&W->out, "\\r", 2); break;
        case '\t': buf_append(&W->out, "\\t", 2); break;
        case '\b': buf_append(&W->out, "\\b", 2); break;
        case '\f': buf_append(&W->out, "\\f", 2); break;
        default: {
            char u[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            buf_append(&W->out, u, 6);
        }
        }
    }
    buf_append(&W->out, "\"", 1);
}

static bool write_value(Writer *W, Value v);

static bool too_deep(Writer *W) {
    return json_fail(W->I, -1, -1, "JSON is nested too deeply (more than %d levels).", JSON_MAX_DEPTH);
}

/* Enters container o: cycle (identity), depth and C-stack checks. */
static bool enter(Writer *W, Obj *o) {
    for (int i = 0; i < W->depth; i++)
        if (W->stack[i] == o)
            return json_fail(W->I, -1, -1, "Can't turn a value that contains itself into JSON.");
    if (W->depth >= JSON_MAX_DEPTH) return too_deep(W);
    if (stack_low(W->I)) return recursion_error(W->I);
    W->stack[W->depth++] = o;
    return true;
}

static bool write_items(Writer *W, Value *items, int count, Obj *o) {
    if (!enter(W, o)) return false;
    if (count == 0) {
        buf_append(&W->out, "[]", 2);
        W->depth--;
        return true;
    }
    buf_append(&W->out, "[", 1);
    for (int i = 0; i < count; i++) {
        if (i) buf_append(&W->out, W->indent >= 0 ? "," : ", ", W->indent >= 0 ? 1 : 2);
        if (W->indent >= 0) newline(W, W->depth);
        if (!write_value(W, items[i])) return false;
    }
    if (W->indent >= 0) newline(W, W->depth - 1);
    buf_append(&W->out, "]", 1);
    W->depth--;
    return true;
}

static int cmp_entry(const void *pa, const void *pb) {
    const struct Entry *x = *(const struct Entry *const *)pa, *y = *(const struct Entry *const *)pb;
    const ObjStr *a = AS_STR(x->key), *b = AS_STR(y->key);
    size_t n = a->len < b->len ? a->len : b->len;
    int c = memcmp(a->chars, b->chars, n);
    if (c) return c;
    return (a->len > b->len) - (a->len < b->len);
}

static bool write_dict(Writer *W, ObjDict *d) {
    Interp *I = W->I;
    if (!enter(W, (Obj *)d)) return false;
    Table *t = &d->t;
    /* every key must be a str (checked in insertion order before anything is written) */
    for (int i = 0; i < t->count; i++) {
        if (t->entries[i].deleted) continue;
        if (!IS_STR(t->entries[i].key)) {
            Buf b;
            buf_init(&b);
            bool ok = value_brief(I, t->entries[i].key, &b);
            if (ok) {
                buf_append(&b, "", 1);
                json_fail(I, -1, -1, "JSON object keys must be strings, got %s.", b.data);
            }
            buf_free(&b);
            return false;
        }
    }
    int n = t->live;
    if (n == 0) {
        buf_append(&W->out, "{}", 2);
        W->depth--;
        return true;
    }
    struct Entry **es = malloc((size_t)n * sizeof *es);
    if (!es) buf_oom();
    int k = 0;
    for (int i = 0; i < t->count; i++)
        if (!t->entries[i].deleted) es[k++] = &t->entries[i];
    if (W->sort) qsort(es, (size_t)n, sizeof *es, cmp_entry);
    buf_append(&W->out, "{", 1);
    bool ok = true;
    for (int i = 0; i < n && ok; i++) {
        if (i) buf_append(&W->out, W->indent >= 0 ? "," : ", ", W->indent >= 0 ? 1 : 2);
        if (W->indent >= 0) newline(W, W->depth);
        write_str(W, AS_STR(es[i]->key));
        buf_append(&W->out, ": ", 2);
        ok = write_value(W, es[i]->value);
    }
    free(es);
    if (!ok) return false;
    if (W->indent >= 0) newline(W, W->depth - 1);
    buf_append(&W->out, "}", 1);
    W->depth--;
    return true;
}

static bool write_value(Writer *W, Value v) {
    Interp *I = W->I;
    switch (v.type) {
    case VAL_VOID: buf_append(&W->out, "null", 4); return true;
    case VAL_BOOL:
        if (v.as.b) buf_append(&W->out, "true", 4);
        else buf_append(&W->out, "false", 5);
        return true;
    case VAL_INT: buf_appendf(&W->out, "%lld", (long long)v.as.i); return true;
    case VAL_FLOAT: {
        char tmp[40];
        format_float_repr(v.as.f, tmp, sizeof tmp);
        if (!isfinite(v.as.f)) return json_fail(I, -1, -1, "Can't turn %s into JSON.", tmp);
        buf_append(&W->out, tmp, strlen(tmp));
        return true;
    }
    case VAL_OBJ: break;
    default: return json_fail(I, -1, -1, "Can't turn %s into JSON.", value_type_name(v));
    }
    switch (v.as.obj->type) {
    case OBJ_STR: write_str(W, AS_STR(v)); return true;
    case OBJ_LIST: return write_items(W, ((ObjList *)v.as.obj)->items, ((ObjList *)v.as.obj)->count, v.as.obj);
    case OBJ_TUPLE: return write_items(W, ((ObjTuple *)v.as.obj)->items, ((ObjTuple *)v.as.obj)->count, v.as.obj);
    case OBJ_DICT: return write_dict(W, (ObjDict *)v.as.obj);
    case OBJ_INSTANCE:
        return json_fail(I, -1, -1, "Can't turn %s %s instance into JSON.", article(value_type_name(v)), value_type_name(v));
    default: return json_fail(I, -1, -1, "Can't turn %s %s into JSON.", article(value_type_name(v)), value_type_name(v));
    }
}

/* indent: void = compact. On success *out is a new unrooted str. */
static bool stringify_value(Interp *I, Value v, Value indent, bool sort, const char *fq, Value *out) {
    int ind = -1;
    if (!IS_VOID(indent) && !IS_UNDEF(indent)) {
        int64_t n;
        if (!arg_int(I, fq, "indent", indent, &n)) return false;
        if (n < 0 || n > 1000)
            return nya_raise(I, ERR_VALUE, "%s() needs indent to be a whole number from 0 to 1000, got %lld.", fq, (long long)n);
        ind = (int)n;
    }
    Writer *W = malloc(sizeof *W);
    if (!W) buf_oom();
    W->I = I;
    buf_init(&W->out);
    W->indent = ind;
    W->sort = sort;
    W->depth = 0;
    ROOT(I, v);
    bool ok = write_value(W, v);
    UNROOT(I, 1);
    if (ok) *out = V_OBJ(str_new(I, W->out.data ? W->out.data : "", W->out.len));
    buf_free(&W->out);
    free(W);
    return ok;
}

FN(j_stringify) {
    BIND("json.stringify", 1, "value", "indent", "sort_keys");
    bool sort = false;
    if (!IS_UNDEF(a[2]) && !arg_bool(I, "json.stringify", "sort_keys", a[2], &sort)) return false;
    return stringify_value(I, a[0], a[1], sort, "json.stringify", out);
}

/* ================= files ================= */

/* filesystem.<name> as a callable (the module is loaded on demand; built-ins are searched first). */
static bool fs_fn(Interp *I, const char *name, Value *fn) {
    ObjModule *m;
    if (!module_load(I, "filesystem", &m)) return false;
    return module_attr_get_c(I, m, name, fn);
}

FN(j_read) {
    BIND("json.read", 1, "path");
    ObjStr *p;
    if (!arg_str(I, "json.read", "path", a[0], &p)) return false;
    ROOT(I, V_OBJ(p));
    Value fn, text;
    bool ok = fs_fn(I, "read_text", &fn) && call_value(I, fn, 1, (Value[]){V_OBJ(p)}, NULL, &text);
    UNROOT(I, 1);
    if (!ok) return false;
    return parse_text(I, AS_STR(text), out);
}

FN(j_write) {
    BIND("json.write", 2, "path", "value", "indent");
    ObjStr *p;
    if (!arg_str(I, "json.write", "path", a[0], &p)) return false;
    Value indent = IS_UNDEF(a[2]) ? V_INT(2) : a[2], text;
    ROOT(I, V_OBJ(p));
    bool ok = stringify_value(I, a[1], indent, false, "json.write", &text);
    if (ok) {
        ROOT(I, text);
        ObjStr *s = AS_STR(text);
        Buf b;
        buf_init(&b);
        buf_append(&b, s->chars, s->len);
        buf_append(&b, "\n", 1);
        Value full = V_OBJ(str_new(I, b.data, b.len));
        buf_free(&b);
        UNROOT(I, 1);
        ROOT(I, full);
        Value fn, r;
        ok = fs_fn(I, "write_text", &fn) && call_value(I, fn, 2, (Value[]){V_OBJ(p), full}, NULL, &r);
        UNROOT(I, 1);
    }
    UNROOT(I, 1);
    if (ok) *out = V_VOID;
    return ok;
}

bool mod_json_init(Interp *I, ObjModule *m) {
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"parse", "json.parse", j_parse},
        {"stringify", "json.stringify", j_stringify},
        {"read", "json.read", j_read},
        {"write", "json.write", j_write},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    return module_add_value(I, m, "JSONError", V_OBJ(I->error_clans[ERR_JSON]));
}
