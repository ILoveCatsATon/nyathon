/* Tree-walking evaluator: expressions and the statements
 * (declarations, assignment, if, expression statements, templates, purr calls).
 *
 * GC rule used throughout: every Value held in a C local across a call that can
 * allocate is ROOTed; eval_expr's result is unrooted, so the caller roots it
 * before its next allocation. Constructs that belong to later tasks raise the
 * honest internal error "'<feature>' isn't implemented yet.". */
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "arith.h"
#include "ast.h"
#include "buf.h"
#include "call.h"
#include "breed.h"
#include "clan.h"
#include "collections.h"
#include "coroutine.h"
#include "common.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "fuzz_sandbox.h"
#include "match.h"
#include "modules.h"
#include "methods.h"
#include "object.h"
#include "types.h"
#include "ustr.h"
#include "vm.h"
#include "zoom.h"

/* ---- small helpers ---- */

static bool unimpl(Interp *I, Node *n, const char *what) {
    if (n) I->cur_node = n;
    return nya_raise(I, ERR_ERROR, "'%s' isn't implemented yet.", what);
}

static const char *feature_name(const Node *n) {
    switch (n->kind) {
    case N_RETURN: return "bring_back";
    case N_FUNC: return "think";
    case N_SHOO: return "shoo";
    case N_DEFER: return "defer";
    case N_DECORATED: return "decorators";
    case N_LAMBDA: return "kitten";
    case N_DICT: return "dict literals";
    case N_SET: return "set literals";
    case N_LISTCOMP:
    case N_DICTCOMP:
    case N_GENEXP: return "comprehensions";
    case N_SLICE: return "slices";
    case N_ATTR:
    case N_OPT_ATTR: return "attribute access";
    case N_MYSELF: return "myself";
    case N_STARRED:
    case N_DOUBLESTARRED: return "unpacking with * or **";
    default: return ast_kind_name(n->kind);
    }
}

static bool is_num(Value v) { return IS_INT(v) || IS_FLOAT(v); }
static double as_dbl(Value v) { return IS_INT(v) ? (double)v.as.i : v.as.f; }

#ifdef NYA_FUZZ /* the fuzz build caps one result at 4M items/bytes: a single allocation cannot be stopped by the byte budget */
#define MAX_RESULT_SIZE ((size_t)1 << 22)
#else
#define MAX_RESULT_SIZE ((size_t)1 << 30)
#endif

static bool too_big(Interp *I, size_t n) { return check_size(I, n); }

static bool bin_type_error(Interp *I, int op, Value a, Value b) {
    bool r = nya_raise(I, ERR_TYPE, "Can't use '%s' with %s and %s.", ast_op_text(op),
                       value_type_name(a), value_type_name(b));
    const char *nm = op_method_name(op);
    if (nm && IS_INSTANCE(b) && hook_lookup(b, nm, NULL))
        nya_hint(I, "Only the left value's '%s' is used. Try putting the %s first.", nm,
                 AS_INSTANCE(b)->clan->name->chars);
    return r;
}

bool arith_overflow(Interp *I, int op) {
    return nya_raise(I, ERR_OVERFLOW, "Integer overflow in %s.", ast_op_text(op));
}

bool arith_zero_div(Interp *I) { return nya_raise(I, ERR_ZERO_DIV, "Division by zero."); }

/* ---- arithmetic ---- */

static bool int_pow(Interp *I, int op, int64_t base, int64_t e, Value *out) {
    int64_t result = 1;
    while (e > 0) {
        if (e & 1 && __builtin_mul_overflow(result, base, &result)) return arith_overflow(I, op);
        e >>= 1;
        if (e && __builtin_mul_overflow(base, base, &base)) return arith_overflow(I, op);
    }
    *out = V_INT(result);
    return true;
}

static bool str_concat(Interp *I, Value a, Value b, Value *out) {
    ObjStr *x = AS_STR(a), *y = AS_STR(b);
    if (!too_big(I, size_add(x->len, y->len))) return false;
    Buf t;
    buf_init(&t);
    buf_append(&t, x->chars, x->len);
    buf_append(&t, y->chars, y->len);
    ObjStr *r = str_new(I, t.data ? t.data : "", t.len);
    buf_free(&t);
    *out = V_OBJ(r);
    return true;
}

static bool list_concat(Interp *I, Value a, Value b, Value *out) {
    ObjList *x = AS_LIST(a), *y = AS_LIST(b);
    if (!too_big(I, size_add((size_t)x->count, (size_t)y->count))) return false;
    int total = x->count + y->count;
    ObjList *r = list_new(I, total);
    if (x->count) memcpy(r->items, x->items, (size_t)x->count * sizeof(Value));
    if (y->count) memcpy(r->items + x->count, y->items, (size_t)y->count * sizeof(Value));
    r->count = total;
    *out = V_OBJ(r);
    return true;
}

static bool repeat(Interp *I, Value seq, int64_t n, Value *out) {
    if (n < 0) n = 0;
    if (IS_STR(seq)) {
        ObjStr *s = AS_STR(seq);
        if (s->len == 0) n = 0;
        if (s->len && (uint64_t)n > MAX_RESULT_SIZE / s->len) return too_big(I, MAX_RESULT_SIZE + 1);
        Buf t;
        buf_init(&t);
        for (int64_t i = 0; i < n; i++) buf_append(&t, s->chars, s->len);
        ObjStr *r = str_new(I, t.data ? t.data : "", t.len);
        buf_free(&t);
        *out = V_OBJ(r);
        return true;
    }
    ObjList *l = AS_LIST(seq);
    if (l->count == 0) n = 0;
    if (l->count && (uint64_t)n > MAX_RESULT_SIZE / (uint64_t)l->count)
        return too_big(I, MAX_RESULT_SIZE + 1);
    int total = (int)(n * l->count);
    ObjList *r = list_new(I, total);
    for (int64_t i = 0; i < n; i++)
        if (l->count) memcpy(r->items + i * l->count, l->items, (size_t)l->count * sizeof(Value));
    r->count = total;
    *out = V_OBJ(r);
    return true;
}

/* Binary arithmetic/bitwise operator `op` (a TokenType). a and b are rooted by
 * the caller. */
static bool arith(Interp *I, int op, Value a, Value b, Value *out);
bool arith_values(Interp *I, int op, Value a, Value b, Value *out) { return arith(I, op, a, b, out); }

static bool arith(Interp *I, int op, Value a, Value b, Value *out) {
    if (IS_INSTANCE(a)) {
        int h = op_binary(I, op, a, b, out); /* the left value's operator method, if it has one */
        if (h) return h > 0;
    }
    if (IS_SET(a) && IS_SET(b) && (op == TOK_PIPE || op == TOK_AMP || op == TOK_MINUS || op == TOK_CARET))
        return set_binop(I, op, a, b, out);
    if (op == TOK_PLUS) {
        if (IS_STR(a) && IS_STR(b)) return str_concat(I, a, b, out);
        if (IS_LIST(a) && IS_LIST(b)) return list_concat(I, a, b, out);
    } else if (op == TOK_STAR) {
        if ((IS_STR(a) || IS_LIST(a)) && IS_INT(b)) return repeat(I, a, b.as.i, out);
        if (IS_INT(a) && (IS_STR(b) || IS_LIST(b))) return repeat(I, b, a.as.i, out);
    }
    if (op == TOK_AMP || op == TOK_PIPE || op == TOK_CARET || op == TOK_LESS_LESS ||
        op == TOK_GREATER_GREATER) {
        if (!IS_INT(a) || !IS_INT(b)) return bin_type_error(I, op, a, b);
        int64_t x = a.as.i, y = b.as.i;
        switch (op) {
        case TOK_AMP: *out = V_INT(x & y); return true;
        case TOK_PIPE: *out = V_INT(x | y); return true;
        case TOK_CARET: *out = V_INT(x ^ y); return true;
        case TOK_LESS_LESS:
            if (y < 0) return nya_raise(I, ERR_VALUE, "Negative shift count.");
            if (x == 0) { *out = V_INT(0); return true; }
            if (y >= 64) return arith_overflow(I, op);
            {
                int64_t r = (int64_t)((uint64_t)x << y);
                if ((r >> y) != x) return arith_overflow(I, op);
                *out = V_INT(r);
            }
            return true;
        default: /* >> */
            if (y < 0) return nya_raise(I, ERR_VALUE, "Negative shift count.");
            *out = V_INT(y >= 64 ? (x < 0 ? -1 : 0) : x >> y);
            return true;
        }
    }
    if (!is_num(a) || !is_num(b)) return bin_type_error(I, op, a, b);
    bool ints = IS_INT(a) && IS_INT(b);
    int64_t x = a.as.i, y = b.as.i;
    double p = as_dbl(a), q = as_dbl(b);
    switch (op) {
    case TOK_PLUS:
        if (ints) return int_arith(I, op, x, y, out);
        *out = V_FLOAT(p + q);
        return true;
    case TOK_MINUS:
        if (ints) return int_arith(I, op, x, y, out);
        *out = V_FLOAT(p - q);
        return true;
    case TOK_STAR:
        if (ints) return int_arith(I, op, x, y, out);
        *out = V_FLOAT(p * q);
        return true;
    case TOK_SLASH:
        if (q == 0) return arith_zero_div(I);
        *out = V_FLOAT(p / q);
        return true;
    case TOK_SLASH_SLASH:
        if (ints) return int_arith(I, op, x, y, out);
        else {
            if (q == 0) return arith_zero_div(I);
            double mod = fmod(p, q), div = (p - mod) / q, fl;
            if (mod != 0) {
                if ((q < 0) != (mod < 0)) div -= 1.0;
            }
            if (div != 0) {
                fl = floor(div);
                if (div - fl > 0.5) fl += 1.0;
            } else fl = copysign(0.0, p / q);
            *out = V_FLOAT(fl);
        }
        return true;
    case TOK_PERCENT:
        if (ints) return int_arith(I, op, x, y, out);
        else {
            if (q == 0) return arith_zero_div(I);
            double r = fmod(p, q);
            if (r == 0) r = copysign(0.0, q);
            else if ((r < 0) != (q < 0)) r += q;
            *out = V_FLOAT(r);
        }
        return true;
    case TOK_STAR_STAR:
        if (ints && y >= 0) return int_pow(I, op, x, y, out);
        if (p == 0 && q < 0) return arith_zero_div(I);
        if (p < 0 && q != floor(q))
            return nya_raise(I, ERR_VALUE, "Can't raise a negative number to a fractional power.");
        {
            double r = pow(p, q);
            if (isinf(r) && isfinite(p) && isfinite(q))
                return nya_raise(I, ERR_OVERFLOW, "Number too big in '**'.");
            *out = V_FLOAT(r);
        }
        return true;
    default:
        return nya_raise(I, ERR_ERROR, "'%s' isn't implemented yet.", ast_op_text(op));
    }
}

bool unary_value(Interp *I, int op, Value a, Value *out) {
    switch (op) {
    case TOK_MINUS:
        if (IS_INSTANCE(a)) {
            int h = op_unary_minus(I, a, out);
            if (h) return h > 0;
        }
        if (IS_INT(a)) {
            if (a.as.i == INT64_MIN) return arith_overflow(I, op);
            *out = V_INT(-a.as.i);
            return true;
        }
        if (IS_FLOAT(a)) { *out = V_FLOAT(-a.as.f); return true; }
        break;
    case TOK_PLUS:
        if (is_num(a)) { *out = a; return true; }
        break;
    case TOK_TILDE:
        if (IS_INT(a)) { *out = V_INT(~a.as.i); return true; }
        break;
    default:
        return nya_raise(I, ERR_ERROR, "'%s' isn't implemented yet.", ast_op_text(op));
    }
    return nya_raise(I, ERR_TYPE, "Can't use '%s' with %s.", ast_op_text(op), value_type_name(a));
}

/* ---- comparison ---- */

#define CMP_MAX_DEPTH 200

static bool ordered(int op, int c) {
    switch (op) {
    case TOK_LESS: return c < 0;
    case TOK_LESS_EQUAL: return c <= 0;
    case TOK_GREATER: return c > 0;
    default: return c >= 0;
    }
}

/* a OP b for < <= > >=. */
static bool order_values(Interp *I, int op, Value a, Value b, bool *res, int depth) {
    if (depth > 0 && stack_low(I)) return recursion_error(I);
    if (IS_INSTANCE(a)) {
        int h = op_compare(I, op, a, b, res); /* `operator <` (and == for the derived forms) */
        if (h) return h > 0;
    }
    if (IS_INT(a) && IS_INT(b)) {
        *res = ordered(op, a.as.i < b.as.i ? -1 : a.as.i > b.as.i);
        return true;
    }
    if (is_num(a) && is_num(b)) {
        if (IS_INT(a) != IS_INT(b)) { /* int vs float: exact, like == */
            bool flip = IS_FLOAT(a);
            int64_t iv = flip ? b.as.i : a.as.i;
            double fv = flip ? a.as.f : b.as.f;
            if (fv != fv) { *res = false; return true; }
            int c; /* sign of (int - float) */
            if (fv >= 9223372036854775808.0) c = -1;
            else if (fv < -9223372036854775808.0) c = 1;
            else {
                double fl = floor(fv);
                int64_t fi = (int64_t)fl;
                c = iv < fi ? -1 : iv > fi ? 1 : (fv > fl ? -1 : 0);
            }
            *res = ordered(op, flip ? -c : c);
            return true;
        }
        double p = as_dbl(a), q = as_dbl(b);
        switch (op) {
        case TOK_LESS: *res = p < q; break;
        case TOK_LESS_EQUAL: *res = p <= q; break;
        case TOK_GREATER: *res = p > q; break;
        default: *res = p >= q; break;
        }
        return true;
    }
    if (IS_STR(a) && IS_STR(b)) {
        ObjStr *x = AS_STR(a), *y = AS_STR(b);
        size_t m = x->len < y->len ? x->len : y->len;
        int c = memcmp(x->chars, y->chars, m);
        if (c == 0) c = x->len < y->len ? -1 : x->len > y->len;
        *res = ordered(op, c);
        return true;
    }
    if (IS_SET(a) && IS_SET(b)) return set_compare(I, op, a, b, res);
    if ((IS_LIST(a) && IS_LIST(b)) || (IS_TUPLE(a) && IS_TUPLE(b))) {
        if (depth > CMP_MAX_DEPTH)
            return nya_raise(I, ERR_RECURSION, "These values are nested too deeply to compare.");
        /* value_equal may run a user hash hook that changes a list: re-read it every step */
        bool is_list = IS_LIST(a);
        for (int i = 0;; i++) {
            const Value *xi, *yi;
            int xn, yn;
            if (is_list) {
                xi = AS_LIST(a)->items; xn = AS_LIST(a)->count;
                yi = AS_LIST(b)->items; yn = AS_LIST(b)->count;
            } else {
                xi = AS_TUPLE(a)->items; xn = AS_TUPLE(a)->count;
                yi = AS_TUPLE(b)->items; yn = AS_TUPLE(b)->count;
            }
            if (i >= xn || i >= yn) {
                *res = ordered(op, xn < yn ? -1 : xn > yn);
                return true;
            }
            Value p = xi[i], q = yi[i];
            bool eq;
            ROOT(I, p);
            ROOT(I, q);
            bool ok = value_equal(I, p, q, &eq);
            if (ok && !eq) ok = order_values(I, op, p, q, res, depth + 1);
            UNROOT(I, 2);
            if (!ok) return false;
            if (!eq) return true;
        }
    }
    bool r = nya_raise(I, ERR_TYPE, "Can't compare %s and %s with '%s'.", value_type_name(a),
                       value_type_name(b), ast_op_text(op));
    if (IS_INSTANCE(b) && !IS_INSTANCE(a) && hook_lookup(b, "operator <", NULL))
        nya_hint(I, "Only the left value's 'operator <' is used. Try putting the %s first.",
                 AS_INSTANCE(b)->clan->name->chars);
    if (IS_VARIANT(a) && IS_VARIANT(b) && !AS_VARIANT(a)->is_ctor && !AS_VARIANT(b)->is_ctor)
        nya_hint(I, "Compare their .value instead.");
    return r;
}

bool value_less(Interp *I, Value a, Value b, bool *res) {
    return order_values(I, TOK_LESS, a, b, res, 0);
}

static bool identical(Value a, Value b) {
    if (a.type != b.type) return false;
    switch (a.type) {
    case VAL_UNDEF:
    case VAL_VOID: return true;
    case VAL_BOOL: return a.as.b == b.as.b;
    case VAL_INT: return a.as.i == b.as.i;
    case VAL_FLOAT: return a.as.f == b.as.f || (isnan(a.as.f) && isnan(b.as.f));
    default: return a.as.obj == b.as.obj;
    }
}

/* `item in seq`. Both are rooted by the caller. */
static bool contains(Interp *I, Value seq, Value item, bool *res) {
    *res = false;
    if (IS_BREED(seq)) { /* x in Mood: is x a value of that breed */
        *res = breed_matches(AS_BREED(seq), item);
        return true;
    }
    if (IS_LIST(seq) || IS_TUPLE(seq)) {
        /* value_equal may run user code that changes the list: re-read count and items each step */
        for (int i = 0;; i++) {
            int n = IS_LIST(seq) ? AS_LIST(seq)->count : AS_TUPLE(seq)->count;
            if (i >= n) return true;
            Value x = IS_LIST(seq) ? AS_LIST(seq)->items[i] : AS_TUPLE(seq)->items[i];
            ROOT(I, x);
            bool ok = value_equal(I, x, item, res);
            UNROOT(I, 1);
            if (!ok) return false;
            if (*res) return true;
        }
    }
    if (IS_STR(seq)) {
        if (!IS_STR(item)) return nya_raise(I, ERR_TYPE, "Can't use 'in' with %s and str.",
                                            value_type_name(item));
        ObjStr *h = AS_STR(seq), *nd = AS_STR(item);
        if (nd->len == 0) { *res = true; return true; }
        for (size_t i = 0; i + nd->len <= h->len; i++)
            if (memcmp(h->chars + i, nd->chars, nd->len) == 0) { *res = true; return true; }
        return true;
    }
    if (IS_RANGE(seq)) {
        int64_t x;
        if (IS_INT(item)) x = item.as.i;
        else if (IS_FLOAT(item) && item.as.f == floor(item.as.f) && fabs(item.as.f) < 9e18)
            x = (int64_t)item.as.f;
        else return true;
        ObjRange *r = AS_RANGE(seq);
        __extension__ typedef __int128 i128;
        i128 diff = (i128)x - (i128)r->start;
        if (diff % r->step != 0) return true;
        i128 idx = diff / r->step;
        *res = idx >= 0 && idx < (i128)range_len(r);
        return true;
    }
    if (IS_DICT(seq) || IS_SET(seq)) {
        Table *t = IS_DICT(seq) ? &AS_DICT(seq)->t : &AS_SET(seq)->t;
        return table_get(I, t, item, NULL, res);
    }
    if (IS_GENERATOR(seq)) { /* walks (and so uses up) the generator until a match */
        for (;;) {
            Value x;
            int r = gen_next(I, AS_GENERATOR(seq), &x);
            if (r < 0) return false;
            if (r == 0) return true;
            if (!value_equal(I, x, item, res)) return false;
            if (*res) return true;
        }
    }
    if (IS_INSTANCE(seq)) {
        int h = hook_contains(I, seq, item, res); /* `contains` first, else walk it like a for loop */
        if (h != 0) return h > 0;
        if (is_iterable(seq)) {
            Iter it;
            if (!iter_begin(I, seq, NULL, &it)) return false;
            Value x;
            int r = 0;
            bool found = false, ok = true;
            while (ok && (r = iter_next(I, &it, &x)) == 1) {
                ok = value_equal(I, x, item, &found); /* value_equal roots x */
                if (ok && found) break;
            }
            if (ok && !found && r < 0) ok = false;
            if (!iter_end(I, &it, found || !ok)) ok = false;
            *res = ok && found;
            return ok;
        }
    }
    return nya_raise(I, ERR_TYPE, "Can't use 'in' with %s and %s.", value_type_name(item),
                     value_type_name(seq));
}

bool compare_values(Interp *I, int op, Value a, Value b, bool *res) {
    switch (op) {
    case TOK_EQUAL_EQUAL: return value_equal(I, a, b, res);
    case TOK_BANG_EQUAL:
        if (!value_equal(I, a, b, res)) return false;
        *res = !*res;
        return true;
    case TOK_LESS:
    case TOK_LESS_EQUAL:
    case TOK_GREATER:
    case TOK_GREATER_EQUAL: return order_values(I, op, a, b, res, 0);
    case TOK_IN: return contains(I, b, a, res);
    case OP_NOT_IN:
        if (!contains(I, b, a, res)) return false;
        *res = !*res;
        return true;
    case TOK_IS: *res = identical(a, b); return true;
    case OP_IS_NOT: *res = !identical(a, b); return true;
    default:
        return nya_raise(I, ERR_ERROR, "'%s' isn't implemented yet.", ast_op_text(op));
    }
}

/* ---- type annotations ---- */

void type_text(const Node *t, Buf *b) {
    switch (t->kind) {
    case N_NAME: buf_append(b, t->as.name.name, strlen(t->as.name.name)); break;
    case N_VOID: buf_append(b, "void", 4); break;
    case N_ATTR:
        type_text(t->as.attr.obj, b);
        buf_append(b, ".", 1);
        buf_append(b, t->as.attr.attr, strlen(t->as.attr.attr));
        break;
    case N_INDEX:
        type_text(t->as.index.obj, b);
        buf_append(b, "[", 1);
        if (t->as.index.index->kind == N_TUPLE) {
            NodeList *l = &t->as.index.index->as.list.items;
            for (int i = 0; i < l->count; i++) {
                if (i) buf_append(b, ", ", 2);
                type_text(l->items[i], b);
            }
        } else type_text(t->as.index.index, b);
        buf_append(b, "]", 1);
        break;
    case N_UNARY:
        type_text(t->as.bin.a, b);
        buf_append(b, "?", 1);
        break;
    case N_BINARY:
        type_text(t->as.bin.a, b);
        buf_append(b, " | ", 3);
        type_text(t->as.bin.b, b);
        break;
    default: buf_append(b, "?", 1); break;
    }
}

static bool clan_matches(const ObjClan *c, Value v) {
    return value_is_instance(c, v) || (c->builtin_type == TY_FLOAT && IS_INT(v));
}

static bool type_matches_in(Interp *I, Node *t, Value v, bool *match, bool catching) {
    if (stack_low(I)) return recursion_error(I);
    switch (t->kind) {
    case N_VOID: *match = IS_VOID(v); return true;
    case N_UNARY:
        if (t->as.bin.op == OP_OPTIONAL) {
            if (IS_VOID(v)) { *match = true; return true; }
            return type_matches_in(I, t->as.bin.a, v, match, catching);
        }
        break;
    case N_BINARY:
        if (t->as.bin.op == TOK_PIPE) {
            if (!type_matches_in(I, t->as.bin.a, v, match, catching)) return false;
            if (*match) return true;
            return type_matches_in(I, t->as.bin.b, v, match, catching);
        }
        break;
    case N_INDEX: return type_matches_in(I, t->as.index.obj, v, match, catching); /* only the outer type */
    case N_NAME:
        if (strcmp(t->as.name.name, "any") == 0) { *match = true; return true; }
        break;
    default: break;
    }
    Value c;
    if (!vm_eval(I, t, &c)) return false;
    if (IS_BREED(c) && !catching) {
        *match = breed_matches(AS_BREED(c), v);
        return true;
    }
    if (!IS_CLAN(c)) {
        if (catching)
            return nya_raise(I, ERR_TYPE, "catch needs an error type, like catch ValueError.");
        Buf b;
        buf_init(&b);
        type_text(t, &b);
        nya_raise(I, ERR_TYPE, "'%s' isn't a type.", b.data ? b.data : "?");
        buf_free(&b);
        return false;
    }
    *match = clan_matches(AS_CLAN(c), v);
    return true;
}

bool type_matches(Interp *I, Node *t, Value v, bool *match) {
    return type_matches_in(I, t, v, match, false);
}

bool catch_matches(Interp *I, Node *t, Value v, bool *match) {
    return type_matches_in(I, t, v, match, true);
}

/* Appends `<type> <repr>` (repr cut at 60 bytes with "...") to `b`, e.g.
 * `str "x"`. false = error raised (repr nesting). */
bool value_brief(Interp *I, Value v, Buf *b) {
    Buf rr;
    buf_init(&rr);
    if (!value_repr(I, v, &rr)) {
        buf_free(&rr);
        return false;
    }
    size_t n = rr.len;
    bool cut = false;
    if (n > 60) {
        n = 60;
        while (n > 0 && ((unsigned char)rr.data[n] & 0xC0) == 0x80) n--;
        cut = true;
    }
    buf_appendf(b, "%s %.*s%s", value_type_name(v), (int)n, rr.data ? rr.data : "",
                cut ? "..." : "");
    buf_free(&rr);
    return true;
}

/* Checks `v` against the declared type `t` of variable `name`; raises the
 * declared-type TypeError at `at` on a mismatch. */
bool check_declared(Interp *I, Node *t, Value v, const char *name, Node *at) {
    bool match;
    if (!type_matches(I, t, v, &match)) return false;
    if (match) return true;
    Buf tt, rr;
    buf_init(&tt);
    buf_init(&rr);
    type_text(t, &tt);
    if (!value_brief(I, v, &rr)) {
        buf_free(&tt);
        buf_free(&rr);
        return false;
    }
    I->cur_node = at;
    nya_raise(I, ERR_TYPE, "'%s' is declared %s but got %s.", name, tt.data ? tt.data : "?",
              rr.data ? rr.data : "");
    buf_free(&tt);
    buf_free(&rr);
    return false;
}

/* ---- variables ---- */

static ObjEnv *env_at(Interp *I, int depth) {
    ObjEnv *e = I->env;
    for (int d = 0; d < depth; d++) {
        NYA_ASSERT(e);
        e = e->parent;
    }
    NYA_ASSERT(e);
    return e;
}

static Value *global_ref(Table *t, const char *name) {
    size_t len = strlen(name);
    return table_get_str(t, name, len, str_hash_bytes(name, len));
}

/* Cached by-name lookup of a global (a depth -1 name node) in the running module's globals,
 * and, when `builtins`, in the builtins after it. NULL if absent (misses are never cached).
 * The node remembers the Value slot it found. It stays valid only while the globals table it was
 * found in is this module's table at the same version (table.h: the version moves on every new
 * key, delete or rebuild, never on an overwrite, and is unique across all tables). A builtins hit
 * also needs the builtins at the same version, and the globals unchanged: a new global of that
 * name bumps the globals' version. A globals hit never needs the builtins. The general lookup
 * (global_ref) stays the reference. */
static Value *global_lookup_slow(Interp *I, Node *n, bool builtins) {
    Table *gt = &I->module->globals;
    if (!n->as.name.hashed) {
        n->as.name.len = strlen(n->as.name.name);
        n->as.name.hash = str_hash_bytes(n->as.name.name, n->as.name.len);
        n->as.name.hashed = true;
    }
    Value *g = table_get_str(gt, n->as.name.name, n->as.name.len, n->as.name.hash);
    bool inb = false;
    if (!g && builtins) {
        g = table_get_str(&I->builtins, n->as.name.name, n->as.name.len, n->as.name.hash);
        inb = true;
    }
    if (g) {
        n->as.name.gtab = gt;
        n->as.name.gver = gt->version;
        n->as.name.bver = I->builtins.version;
        n->as.name.slotp = g;
        n->as.name.in_builtins = inb;
    }
    return g;
}

static inline Value *global_lookup(Interp *I, Node *n, bool builtins) {
    Table *gt = &I->module->globals;
    if (n->as.name.gtab == gt && n->as.name.gver == gt->version) {
        if (!n->as.name.in_builtins) return n->as.name.slotp;
        if (!builtins) return NULL; /* globals still lack the name */
        if (n->as.name.bver == I->builtins.version) return n->as.name.slotp;
    }
    return global_lookup_slow(I, n, builtins);
}

bool name_no_value(Interp *I, Node *n) {
    I->cur_node = n;
    return nya_raise(I, ERR_NAME, "'%s' is declared but has no value yet.", n->as.name.name);
}

/* True if `t` (a declaration target) binds `name`. */
static bool target_binds(const Node *t, const char *name) {
    switch (t->kind) {
    case N_NAME: return strcmp(t->as.name.name, name) == 0;
    case N_STARRED: return target_binds(t->as.bin.a, name);
    case N_TUPLE:
    case N_LIST:
        for (int i = 0; i < t->as.list.items.count; i++)
            if (target_binds(t->as.list.items.items[i], name)) return true;
        return false;
    default: return false;
    }
}

/* Does this `adopt` / `from ... adopt` statement bind `name`? (`from x adopt *` binds nothing static.) */
static bool adopt_binds(const Node *n, const char *name) {
    if (!n->as.adopt.is_from) {
        if (n->as.adopt.alias) return strcmp(n->as.adopt.alias, name) == 0;
        const char *dot = strchr(n->as.adopt.module, '.');
        size_t len = dot ? (size_t)(dot - n->as.adopt.module) : strlen(n->as.adopt.module);
        return strlen(name) == len && strncmp(n->as.adopt.module, name, len) == 0;
    }
    for (int i = 0; i < n->as.adopt.names.count; i++) {
        const Node *it = n->as.adopt.names.items[i];
        if (strcmp(it->as.adopt.alias ? it->as.adopt.alias : it->as.adopt.module, name) == 0)
            return true;
    }
    return false;
}

/* Does a cat/fixed/for anywhere in the module-level statements (not inside
 * functions) declare `name`? Only used to word the error for a global that
 * was declared on a path that didn't run. elif chains are walked iteratively. */
static bool module_declares(const Node *n, const char *name) {
    while (n) {
        switch (n->kind) {
        case N_PROGRAM:
        case N_BLOCK:
            for (int i = 0; i < n->as.block.stmts.count; i++)
                if (module_declares(n->as.block.stmts.items[i], name)) return true;
            return false;
        case N_DECL:
            for (int i = 0; i < n->as.decl.targets.count; i++)
                if (target_binds(n->as.decl.targets.items[i], name)) return true;
            return false;
        case N_ADOPT: return adopt_binds(n, name);
        case N_FOR:
            for (int i = 0; i < n->as.forl.targets.count; i++)
                if (target_binds(n->as.forl.targets.items[i], name)) return true;
            n = n->as.forl.body;
            continue;
        case N_WHILE:
        case N_REPEAT: n = n->as.loop.body; continue;
        case N_IF:
            if (module_declares(n->as.cond.then, name)) return true;
            n = n->as.cond.els;
            continue;
        default: return false;
        }
    }
    return false;
}

static bool undefined_global(Interp *I, Node *n) {
    const char *name = n->as.name.name;
    I->cur_node = n;
    const Node *prog = I->module ? I->module->program : NULL; /* the running module's own AST */
    if (prog) {
        const Node *p = prog;
        for (int i = 0; i < p->as.block.top_think_count; i++) {
            if (strcmp(p->as.block.top_thinks[i].name, name) == 0) {
                nya_raise(I, ERR_NAME, "'%s' is defined later (line %d).", name,
                          p->as.block.top_thinks[i].line);
                nya_hint(I, "Call it after its definition.");
                return false;
            }
        }
    }
    if (prog && module_declares(prog, name)) return name_no_value(I, n);
    Table *tabs[2] = {&I->module->globals, &I->builtins};
    size_t total = 0;
    for (int t = 0; t < 2; t++) total += (size_t)tabs[t]->count;
    const char **cands = malloc(size_mul(total + 1, sizeof(char *)));
    if (!cands) buf_oom();
    int nc = 0;
    for (int t = 0; t < 2; t++)
        for (int i = 0; i < tabs[t]->count; i++)
            if (!tabs[t]->entries[i].deleted && IS_STR(tabs[t]->entries[i].key))
                cands[nc++] = AS_STR(tabs[t]->entries[i].key)->chars;
    cands[nc++] = "is_main"; /* answered per module, not a table entry */
    const char *best = closest_name(name, cands, nc); /* keys live in rooted tables */
    free(cands);
    nya_raise(I, ERR_NAME, "Undefined variable '%s'.", name);
    if (best) nya_hint(I, "Did you mean '%s'?", best);
    return false;
}

bool eval_read_name(Interp *I, Node *n, Value *out) {
    if (n->as.name.depth >= 0) {
        ObjEnv *e = env_at(I, n->as.name.depth);
        Value v = e->slots[n->as.name.slot];
        if (IS_UNDEF(v)) return name_no_value(I, n);
        *out = v;
        return true;
    }
    Value *g = global_lookup(I, n, true);
    if (!g && strcmp(n->as.name.name, "is_main") == 0) { /* answered per module */
        *out = V_BOOL(I->module->is_main);
        return true;
    }
    if (!g) return undefined_global(I, n);
    if (IS_UNDEF(*g)) return name_no_value(I, n);
    *out = *g;
    return true;
}

static void set_flag_table(Interp *I, Table *t, ObjStr *key, bool on, Value v) {
    if (on) {
        table_set(I, t, V_OBJ(key), v);
    } else if (t->count) {
        bool found;
        table_delete(I, t, V_OBJ(key), &found);
    }
}

/* nfixed / ntyped mirror the live entries of the two flag tables; call after any set_flag_table. */
static void sync_flag_counts(ObjModule *m) {
    m->nfixed = m->global_fixed.live;
    m->ntyped = m->global_types.live;
}

/* Declared type of local `slot` of env `e` (param annotation or `cat x: T`), or
 * NULL. *args / **kw slots are skipped: their annotation types the elements. */
static Node *slot_type(ObjEnv *e, int slot) {
    Node *fn = e->fn;
    if (!fn || !fn->as.func.slot_types) return NULL;
    Node *t = fn->as.func.slot_types[slot];
    if (!t) return NULL;
    NodeList *ps = &fn->as.func.params;
    for (int i = 0; i < ps->count; i++)
        if (ps->items[i]->as.param.slot == slot && ps->items[i]->as.param.kind != 0) return NULL;
    return t;
}

/* Binds v to the name node. v is rooted by the caller. */
bool eval_bind_name(Interp *I, Node *n, Value v, const BindCtx *c) {
    const char *name = n->as.name.name;
    if (n->as.name.depth >= 0) {
        ObjEnv *e = env_at(I, n->as.name.depth);
        Node *t = c->decl ? c->type : slot_type(e, n->as.name.slot);
        if (t && !IS_UNDEF(v)) {
            /* the annotation was resolved in the declaring function's scope */
            ObjEnv *saved = I->env;
            I->env = e;
            bool ok = check_declared(I, t, v, name, n);
            I->env = saved;
            if (!ok) return false;
        }
        e->slots[n->as.name.slot] = v;
        return true;
    }
    ObjModule *m = I->module;
    Value *g = global_lookup(I, n, false);
    if (!c->decl) {
        if (g) { /* plain assignment to an existing global */
            if (m->nfixed && global_ref(&m->global_fixed, name)) {
                I->cur_node = n;
                return nya_raise(I, ERR_TYPE, "'%s' is fixed and can't be changed.", name);
            }
            if (m->ntyped) {
                Value *tv = global_ref(&m->global_types, name);
                if (tv && !check_declared(I, (Node *)(intptr_t)tv->as.i, v, name, n)) return false;
                g = global_lookup(I, n, false); /* the check may have run user code */
            }
            *g = v;
            return true;
        }
        if (!c->create) { /* assignment never creates a global */
            I->cur_node = n;
            nya_raise(I, ERR_NAME, "'%s' was never declared.", name);
            nya_hint(I, "To create a new variable, write: cat %s = ...", name);
            return false;
        }
    } else if (c->type && !IS_UNDEF(v) && !check_declared(I, c->type, v, name, n)) {
        return false;
    }
    /* create the global, or rebind it through a declaration */
    bool flags = c->decl && (c->fixed || c->type || m->nfixed || m->ntyped);
    if (g && !flags) {
        *g = v;
        return true;
    }
    ObjStr *key = str_intern(I, name, strlen(name)); /* strong: stays alive */
    if (!table_set(I, &I->module->globals, V_OBJ(key), v)) return false;
    if (flags) {
        set_flag_table(I, &I->module->global_fixed, key, c->fixed, V_BOOL(true));
        set_flag_table(I, &I->module->global_types, key, c->type != NULL,
                       V_INT((int64_t)(intptr_t)c->type));
        sync_flag_counts(I->module);
    }
    return true;
}

/* The checks before unpacking `v` (length n = seq_length(v)) into nt targets, star = the index
 * of the *star target or -1. */
static bool unpack_check(Interp *I, Value v, int64_t n, int nt, int star) {
    if (n < 0)
        return nya_raise(I, ERR_TYPE, "Can't unpack a value of type %s.", value_type_name(v));
    if (star < 0 && n != nt)
        return nya_raise(I, ERR_VALUE, "Expected %d value%s to unpack but got %lld.", nt,
                         nt == 1 ? "" : "s", (long long)n);
    if (star >= 0 && n < nt - 1)
        return nya_raise(I, ERR_VALUE, "Expected at least %d value%s to unpack but got %lld.",
                         nt - 1, nt - 1 == 1 ? "" : "s", (long long)n);
    if (star >= 0 && !too_big(I, (size_t)n)) return false;
    return true;
}

/* Unpacks `v` (rooted) into the targets, with one optional *star target. */
static bool unpack_seq(Interp *I, NodeList *targets, Value v, const BindCtx *c) {
    int64_t n = seq_length(v);
    int star = -1;
    for (int i = 0; i < targets->count; i++)
        if (targets->items[i]->kind == N_STARRED) { star = i; break; }
    int nt = targets->count;
    if (!unpack_check(I, v, n, nt, star)) return false;
    int64_t pos = 0;
    for (int i = 0; i < nt; i++) {
        Node *t = targets->items[i];
        Value item;
        if (i == star) {
            int64_t cnt = n - (nt - 1);
            ObjList *l = list_new(I, (int)cnt);
            item = V_OBJ(l);
            ROOT(I, item);
            for (int64_t k = 0; k < cnt; k++) {
                Value e;
                seq_at(I, v, pos + k, &e);
                ROOT(I, e);
                list_push(I, l, e);
                UNROOT(I, 1);
            }
            pos += cnt;
            bool ok = bind_target(I, t->as.bin.a, item, c);
            UNROOT(I, 1);
            if (!ok) return false;
        } else {
            seq_at(I, v, pos++, &item);
            if (!bind_target(I, t, item, c)) return false;
        }
    }
    return true;
}

bool unpack_targets(Interp *I, NodeList *targets, Value v, const BindCtx *c) {
    if (!IS_LIST(v) && !IS_GENERATOR(v) && !IS_INSTANCE(v)) return unpack_seq(I, targets, v, c);
    /* a target like v[0:] may change the source, and a generator is not a sequence: unpack a snapshot */
    ObjList *snap;
    if (!collect_items(I, v, NULL, &snap)) return false;
    ROOT(I, V_OBJ(snap));
    bool ok = unpack_seq(I, targets, V_OBJ(snap), c);
    UNROOT(I, 1);
    return ok;
}

bool unpack_values(Interp *I, Value v, int nt, int star, Value *out) {
    bool snapped = IS_LIST(v) || IS_GENERATOR(v) || IS_INSTANCE(v); /* as unpack_targets */
    if (snapped) {
        ObjList *snap;
        if (!collect_items(I, v, NULL, &snap)) return false;
        v = V_OBJ(snap);
        ROOT(I, v);
    }
    int64_t n = seq_length(v);
    bool ok = unpack_check(I, v, n, nt, star);
    for (int64_t i = 0, pos = 0; ok && i < nt; i++) {
        if (i == star) {
            int64_t cnt = n - (nt - 1);
            ObjList *l = list_new(I, (int)cnt);
            out[i] = V_OBJ(l); /* out is GC-marked: the list stays alive while it fills */
            for (int64_t k = 0; k < cnt; k++) {
                Value e;
                seq_at(I, v, pos + k, &e);
                ROOT(I, e);
                list_push(I, l, e);
                UNROOT(I, 1);
            }
            pos += cnt;
        } else {
            seq_at(I, v, pos++, &out[i]);
        }
    }
    if (snapped) UNROOT(I, 1);
    return ok;
}

/* cat {name, age} = dict: each name takes the value of the same string key. */
static bool unpack_dict(Interp *I, NodeList *names, Value v, const BindCtx *c) {
    if (!IS_DICT(v))
        return nya_raise(I, ERR_TYPE, "Can't unpack a value of type %s by key.", value_type_name(v));
    for (int i = 0; i < names->count; i++) {
        Node *nm = names->items[i];
        ObjStr *key = str_intern(I, nm->as.name.name, strlen(nm->as.name.name));
        ROOT(I, V_OBJ(key));
        Value item;
        bool found;
        I->cur_node = nm;
        bool ok = table_get(I, &AS_DICT(v)->t, V_OBJ(key), &item, &found);
        if (ok && !found) ok = key_error(I, v, V_OBJ(key));
        if (ok) ok = bind_target(I, nm, item, c);
        UNROOT(I, 1);
        if (!ok) return false;
    }
    return true;
}

bool bind_target(Interp *I, Node *t, Value v, const BindCtx *c) {
    if (stack_low(I)) return recursion_error(I);
    bool ok;
    ROOT(I, v);
    switch (t->kind) {
    case N_NAME: ok = eval_bind_name(I, t, v, c); break;
    case N_TUPLE:
    case N_LIST: ok = unpack_targets(I, &t->as.list.items, v, c); break;
    case N_DICT_PATTERN_TARGET: ok = unpack_dict(I, &t->as.list.items, v, c); break;
    case N_INDEX:
    case N_SLICE:
    case N_ATTR: ok = assign_postfix(I, t, v); break;
    default: ok = unimpl(I, t, "assignment to this kind of target"); break;
    }
    UNROOT(I, 1);
    return ok;
}

/* ---- templates ---- */

static bool eval_template(Interp *I, Node *n, Value *out) {
    Buf b;
    buf_init(&b);
    NodeList *parts = &n->as.tmpl.parts;
    for (int i = 0; i < parts->count; i++) {
        Node *p = parts->items[i];
        if (p->kind == N_STRING) {
            buf_append(&b, p->as.str.s, (size_t)p->as.str.len);
            continue;
        }
        if (p->kind != N_BINARY || (p->as.bin.op != OP_FORMAT && p->as.bin.op != OP_FORMAT_DEBUG)) {
            buf_free(&b);
            return unimpl(I, p, "this kind of template part");
        }
        Value v;
        if (!eval_expr(I, p->as.bin.a, &v)) {
            buf_free(&b);
            return false;
        }
        /* value_str/format_spec root v themselves and only write to the malloc'd b; nothing else is held across them */
        I->cur_node = p;
        Node *spec = p->as.bin.b;
        if (spec && spec->kind != N_STRING) {
            buf_free(&b);
            return unimpl(I, spec, "interpolation inside a format spec");
        }
        bool ok;
        if (spec) ok = format_spec(I, v, spec->as.str.s, spec->as.str.len, &b);
        else if (p->as.bin.op == OP_FORMAT_DEBUG) ok = value_repr(I, v, &b);
        else ok = value_str(I, v, &b);
        if (!ok) {
            buf_free(&b);
            return false;
        }
    }
    ObjStr *s = str_new(I, b.data ? b.data : "", b.len);
    buf_free(&b);
    *out = V_OBJ(s);
    return true;
}

static bool eval_chain(Interp *I, Node *n, Value *out, bool *sc);

static bool is_postfix(const Node *n) {
    switch (n->kind) {
    case N_ATTR: case N_OPT_ATTR: case N_INDEX: case N_OPT_INDEX: case N_CALL: case N_SLICE:
        return true;
    default: return false;
    }
}

/* Evaluates the base of a postfix link; a short-circuited optional chain
 * below it sets *sc. */
static bool eval_base(Interp *I, Node *base, Value *out, bool *sc) {
    if (is_postfix(base)) return eval_chain(I, base, out, sc);
    return eval_expr(I, base, out);
}

/* ---- calls ---- */

/* Adds name -> v to the keyword dict (kw is rooted by the caller). */
bool call_kw_add(Interp *I, ObjDict *kw, ObjStr *key, Value v, Node *at) {
    bool found;
    ROOT(I, V_OBJ(key));
    ROOT(I, v);
    bool ok = table_get(I, &kw->t, V_OBJ(key), NULL, &found);
    if (ok && found) {
        I->cur_node = at;
        ok = nya_raise(I, ERR_TYPE, "The argument '%s' is given twice.", key->chars);
    }
    if (ok) ok = table_set(I, &kw->t, V_OBJ(key), v);
    UNROOT(I, 2);
    return ok;
}

bool call_kw_merge(Interp *I, Node *a, Value d, ObjDict *kw) {
    if (!IS_DICT(d)) {
        I->cur_node = a;
        return nya_raise(I, ERR_TYPE, "'**' needs a dict, got %s.", value_type_name(d));
    }
    bool ok = true;
    ROOT(I, d);
    Table *t = &AS_DICT(d)->t;
    for (int j = 0; j < t->count && ok; j++) {
        struct Entry *e = &t->entries[j];
        if (e->deleted) continue;
        if (!IS_STR(e->key)) {
            I->cur_node = a;
            ok = nya_raise(I, ERR_TYPE, "Keyword names must be strings.");
            break;
        }
        ok = call_kw_add(I, kw, AS_STR(e->key), e->value, a);
    }
    UNROOT(I, 1);
    return ok;
}

bool call_spread_check(Interp *I, Node *a, Value sq) {
    if (is_iterable(sq)) return true;
    I->cur_node = a;
    return nya_raise(I, ERR_TYPE, "Can't spread a value of type %s with '*'.", value_type_name(sq));
}

static bool eval_call(Interp *I, Node *n, Value callee, Value *out) {
    NodeList *args = &n->as.call.args;
    size_t cap = args->count ? (size_t)args->count : 1;
    /* A short argument list lives in this frame; only a longer one, or one that grows through a
     * `*` spread, moves to malloc'd memory (heap). Neither array is scanned by the GC: every value
     * in it is pushed on the root stack as it is stored (nroot), exactly as with the old malloc'd
     * array. The callee copies what it keeps (bind_args, tuples, lists), never the pointer. */
    Value small[8];
    Value *argv = small;
    bool heap = false;
    if (cap > 8) {
        argv = malloc(size_mul(cap, sizeof(Value)));
        if (!argv) buf_oom();
        heap = true;
    }
    int argc = 0, nroot = 0; /* every root pushed below is popped together at the end */
    ObjDict *kw = NULL;
    bool ok = true;
    for (int i = 0; i < args->count && ok; i++) {
        Node *a = args->items[i];
        if ((a->kind == N_KWARG || a->kind == N_DOUBLESTARRED) && !kw) {
            kw = dict_new(I);
            ROOT(I, V_OBJ(kw));
            nroot++;
        }
        if (a->kind == N_KWARG) {
            Value v;
            if (!(ok = eval_expr(I, a->as.kwarg.value, &v))) break;
            ROOT(I, v);
            ObjStr *key = str_intern(I, a->as.kwarg.name, strlen(a->as.kwarg.name));
            ok = call_kw_add(I, kw, key, v, a);
            UNROOT(I, 1);
        } else if (a->kind == N_DOUBLESTARRED) {
            Value d;
            if (!(ok = eval_expr(I, a->as.bin.a, &d))) break;
            ok = call_kw_merge(I, a, d, kw);
        } else if (a->kind == N_STARRED) {
            Value sq;
            if (!(ok = eval_expr(I, a->as.bin.a, &sq))) break;
            if (!(ok = call_spread_check(I, a, sq))) break;
            ROOT(I, sq);
            nroot++;
            ObjList *items;
            if (!(ok = collect_items(I, sq, a, &items))) break;
            ROOT(I, V_OBJ(items)); /* keeps every spread value alive */
            nroot++;
            cap = size_add(cap, (size_t)items->count);
            Value *nv;
            if (heap) {
                nv = realloc(argv, size_mul(cap, sizeof(Value)));
                if (!nv) buf_oom();
            } else { /* the first spread: leave the frame array for a bigger one */
                nv = malloc(size_mul(cap, sizeof(Value)));
                if (!nv) buf_oom();
                memcpy(nv, small, (size_t)argc * sizeof(Value));
                heap = true;
            }
            argv = nv;
            for (int j = 0; j < items->count; j++) argv[argc++] = items->items[j];
        } else {
            Value v;
            if (!(ok = eval_expr(I, a, &v))) break;
            ROOT(I, v);
            nroot++;
            argv[argc++] = v;
        }
    }
    if (ok) {
        I->cur_node = n;
        ok = call_value(I, callee, argc, argv, kw, out);
    }
    UNROOT(I, nroot);
    if (heap) free(argv);
    return ok;
}

/* Postfix chain: attribute, index, slice and call links. A `?.`/`?[` link on a
 * void value turns the rest of the chain into void (*sc). */
static bool eval_chain(Interp *I, Node *n, Value *out, bool *sc) {
    I->cur_node = n;
    Node *base;
    bool optional = false;
    switch (n->kind) {
    case N_ATTR: base = n->as.attr.obj; break;
    case N_OPT_ATTR: base = n->as.attr.obj; optional = true; break;
    case N_INDEX: base = n->as.index.obj; break;
    case N_OPT_INDEX: base = n->as.index.obj; optional = true; break;
    case N_SLICE: base = n->as.slice.obj; break;
    default: base = n->as.call.callee; break;
    }
    Value b;
    if (!eval_base(I, base, &b, sc)) return false;
    if (*sc) { *out = V_VOID; return true; }
    if (optional && IS_VOID(b)) {
        *sc = true;
        *out = V_VOID;
        return true;
    }
    ROOT(I, b);
    bool ok;
    switch (n->kind) {
    case N_INDEX:
    case N_OPT_INDEX: {
        Value idx;
        ok = eval_expr(I, n->as.index.index, &idx);
        if (ok) {
            I->cur_node = n;
            ok = index_get(I, b, idx, out);
        }
        break;
    }
    case N_CALL: ok = eval_call(I, n, b, out); break;
    case N_SLICE: ok = eval_slice(I, n, b, out); break;
    default: /* N_ATTR, N_OPT_ATTR */
        ok = attr_get(I, b, n->as.attr.attr, out);
        break;
    }
    UNROOT(I, 1);
    return ok;
}

/* ---- expressions ---- */

static bool eval_range(Interp *I, Node *n, Value *out) {
    Node *s = n->as.range.start, *e = n->as.range.end;
    if (!s || !e) return unimpl(I, n, "open-ended ranges");
    Value a, b, st = V_VOID;
    if (!eval_expr(I, s, &a)) return false;
    ROOT(I, a);
    bool ok = eval_expr(I, e, &b);
    if (ok) {
        ROOT(I, b);
        if (n->as.range.step) ok = eval_expr(I, n->as.range.step, &st);
        if (ok) {
            ROOT(I, st);
            I->cur_node = n;
            ok = range_make(I, a, b, st, n->as.range.exclusive, out);
            UNROOT(I, 1);
        }
        UNROOT(I, 1);
    }
    UNROOT(I, 1);
    return ok;
}

static bool eval_compare(Interp *I, Node *n, Value *out) {
    NodeList *ops = &n->as.cmp.operands;
    Value left;
    if (!eval_expr(I, ops->items[0], &left)) return false;
    bool lr = IS_OBJ(left); /* is left on the root stack? Non-objects need no root. */
    if (lr) ROOT(I, left);
    *out = V_BOOL(true);
    for (int i = 1; i < ops->count; i++) {
        Value right;
        if (!eval_expr(I, ops->items[i], &right)) {
            if (lr) UNROOT(I, 1);
            return false;
        }
        int op = n->as.cmp.ops[i - 1];
        I->cur_node = n;
        bool res;
        bool ok;
        /* Fast path: int vs int for < <= > >= == != cannot fail and needs no roots. Each
         * operand was still evaluated once, in order. Bools are not ints and take the general
         * path, as do `in`, `is` and every other operand type. */
        if (IS_INT(left) && IS_INT(right) &&
            (op == TOK_LESS || op == TOK_LESS_EQUAL || op == TOK_GREATER ||
             op == TOK_GREATER_EQUAL || op == TOK_EQUAL_EQUAL || op == TOK_BANG_EQUAL)) {
            int64_t x = left.as.i, y = right.as.i;
            switch (op) {
            case TOK_LESS: res = x < y; break;
            case TOK_LESS_EQUAL: res = x <= y; break;
            case TOK_GREATER: res = x > y; break;
            case TOK_GREATER_EQUAL: res = x >= y; break;
            case TOK_EQUAL_EQUAL: res = x == y; break;
            default: res = x != y; break;
            }
            ok = true;
        } else {
            if (!lr) ROOT(I, left);
            ROOT(I, right);
            ok = compare_values(I, op, left, right, &res);
            UNROOT(I, 2);
            lr = false;
        }
        if (!ok) return false;
        if (!res) {
            *out = V_BOOL(false);
            return true;
        }
        left = right;
        if (i + 1 < ops->count) {
            lr = IS_OBJ(left);
            if (lr) ROOT(I, left);
        } else return true;
    }
    if (lr) UNROOT(I, 1);
    return true;
}

/* `elder.name`: the method/attribute `name` found from the parent of the clan that defined
 * the running method (ObjEnv.owner), bound to the running method's `myself`. */
bool elder_get(Interp *I, Node *n, ObjClan *owner, Value self, Value *out) {
    NYA_ASSERT(owner);
    if (!owner->parent) {
        return nya_raise(I, ERR_ATTRIBUTE, "%s has no parent clan, so 'elder' has nothing to call.",
                         owner->name->chars);
    }
    ObjClan *where;
    Value *m = clan_find(owner->parent, n->as.name.name, &where);
    if (!m) {
        return nya_raise(I, ERR_ATTRIBUTE, "The parent clans of %s have no attribute '%s'.",
                         owner->name->chars, n->as.name.name);
    }
    return member_read(I, self, where, n->as.name.name, m, out);
}

static bool eval_elder(Interp *I, Node *n, Value *out) {
    ObjEnv *e = env_at(I, n->as.name.depth);
    return elder_get(I, n, e->owner, e->slots[n->as.name.slot], out);
}

bool eval_expr(Interp *I, Node *n, Value *out) {
    I->cur_node = n;
    FUZZ_STEP_BOOL(I);
    if (stack_low(I)) return recursion_error(I); /* generator stacks are small */
    switch (n->kind) {
    case N_INT: *out = V_INT(n->as.ival); return true;
    case N_FLOAT: *out = V_FLOAT(n->as.fval); return true;
    case N_BOOL: *out = V_BOOL(n->as.bval); return true;
    case N_VOID: *out = V_VOID; return true;
    case N_STRING: /* one interned value per literal node; the intern table is a strong GC root */
        if (!n->as.str.obj) n->as.str.obj = str_intern(I, n->as.str.s, (size_t)n->as.str.len);
        else if (I->gc_stress && !I->in_gc) gc_collect(I); /* as a fresh allocation would (env_acquire) */
        *out = V_OBJ(n->as.str.obj);
        return true;
    case N_TEMPLATE: return eval_template(I, n, out);
    case N_NAME: return eval_read_name(I, n, out);
    case N_MYSELF: *out = env_at(I, n->as.name.depth)->slots[n->as.name.slot]; return true;
    case N_ELDER: return eval_elder(I, n, out);
    case N_WAIT_FOR: {
        Value a;
        if (!eval_expr(I, n->as.ret.value, &a)) return false;
        I->cur_node = n; /* the frame of a zoom call's body points at this wait_for */
        return zoom_wait(I, a, out);
    }
    case N_UNARY: {
        Value a;
        if (!eval_expr(I, n->as.bin.a, &a)) return false;
        I->cur_node = n;
        return unary_value(I, n->as.bin.op, a, out);
    }
    case N_NOT: {
        Value a;
        if (!eval_expr(I, n->as.bin.a, &a)) return false;
        *out = V_BOOL(!value_truthy(a));
        return true;
    }
    case N_BINARY: {
        Value a, b;
        if (!eval_expr(I, n->as.bin.a, &a)) return false;
        /* A non-object left value (int, float, bool, void) needs no GC root. */
        bool ra = IS_OBJ(a);
        if (ra) ROOT(I, a);
        if (!eval_expr(I, n->as.bin.b, &b)) {
            if (ra) UNROOT(I, 1);
            return false;
        }
        I->cur_node = n;
        /* Fast path: int OP int for + - * // % runs inline, before any rooting. int_arith
         * holds the same overflow and floor rules as arith(), and I->cur_node is already n,
         * so errors point where they always did. Everything else takes the general path. */
        if (IS_INT(a) && IS_INT(b)) {
            int op = n->as.bin.op;
            if (op == TOK_PLUS || op == TOK_MINUS || op == TOK_STAR || op == TOK_SLASH_SLASH ||
                op == TOK_PERCENT)
                return int_arith(I, op, a.as.i, b.as.i, out);
        }
        if (!ra) ROOT(I, a);
        ROOT(I, b);
        bool ok = arith(I, n->as.bin.op, a, b, out);
        UNROOT(I, 2);
        return ok;
    }
    case N_COMPARE: return eval_compare(I, n, out);
    case N_AND:
    case N_OR:
    case N_COALESCE: {
        Value a;
        if (!eval_expr(I, n->as.bin.a, &a)) return false;
        bool done = n->kind == N_AND ? !value_truthy(a)
                  : n->kind == N_OR ? value_truthy(a) : !IS_VOID(a);
        if (done) { *out = a; return true; }
        return eval_expr(I, n->as.bin.b, out);
    }
    case N_TERNARY: {
        Value c;
        if (!eval_expr(I, n->as.cond.cond, &c)) return false;
        bool t = value_truthy(c) != n->as.cond.negate;
        return eval_expr(I, t ? n->as.cond.then : n->as.cond.els, out);
    }
    case N_MATCH: return eval_match(I, n, out);
    case N_RANGE: return eval_range(I, n, out);
    case N_LIST:
    case N_TUPLE:
    case N_SET:
    case N_DICT:
    case N_LISTCOMP:
    case N_SETCOMP:
    case N_GENEXP:
    case N_DICTCOMP: return eval_collection(I, n, out);
    case N_WALRUS: {
        Value v;
        if (!eval_expr(I, n->as.bin.b, &v)) return false;
        ROOT(I, v);
        BindCtx c = {.create = true};
        bool ok = eval_bind_name(I, n->as.bin.a, v, &c);
        UNROOT(I, 1);
        *out = v;
        return ok;
    }
    case N_LAMBDA: *out = V_OBJ(function_new(I, n, I->env)); return true;
    case N_ATTR: case N_OPT_ATTR: case N_INDEX: case N_OPT_INDEX: case N_CALL: case N_SLICE: {
        bool sc = false;
        return eval_chain(I, n, out, &sc);
    }
    default: return unimpl(I, n, feature_name(n));
    }
}

/* ---- statements ---- */
/* ---- functions ---- */

static bool bind_decl_name(Interp *I, Node *fn, const char *name, int slot, Value v) {
    if (slot >= 0) {
        I->env->slots[slot] = v;
        return true;
    }
    if (I->module->nfixed && global_ref(&I->module->global_fixed, name)) {
        I->cur_node = fn;
        return nya_raise(I, ERR_TYPE, "'%s' is fixed and can't be changed.", name);
    }
    ObjStr *key = str_intern(I, name, strlen(name)); /* strong */
    if (!table_set(I, &I->module->globals, V_OBJ(key), v)) return false;
    set_flag_table(I, &I->module->global_types, key, false, V_VOID); /* like a plain `cat`: no type */
    sync_flag_counts(I->module);
    return true;
}

static bool bind_func_name(Interp *I, Node *fn, Value v) {
    return bind_decl_name(I, fn, fn->as.func.name, fn->as.func.slot, v);
}

bool exec_clan(Interp *I, Node *n) {
    Value v;
    if (!clan_define(I, n, &v)) return false;
    ROOT(I, v);
    bool ok = bind_decl_name(I, n, n->as.clan.name, n->as.clan.slot, v);
    UNROOT(I, 1);
    return ok;
}

bool exec_breed(Interp *I, Node *n) {
    Value v;
    if (!breed_define(I, n, &v)) return false;
    ROOT(I, v);
    bool ok = bind_decl_name(I, n, n->as.breed.name, n->as.breed.slot, v);
    UNROOT(I, 1);
    return ok;
}

static bool exec_func(Interp *I, Node *n) {
    ObjFunction *f = function_new(I, n, I->env);
    ROOT(I, V_OBJ(f));
    bool ok = bind_func_name(I, n, V_OBJ(f));
    UNROOT(I, 1);
    return ok;
}

static bool make_func(Interp *I, void *arg, Value *out) {
    *out = V_OBJ(function_new(I, (Node *)arg, I->env));
    return true;
}

static bool make_clan(Interp *I, void *arg, Value *out) { return clan_define(I, (Node *)arg, out); }

/* `@d1 @d2 think f...` / `@d clan X:`: decorator expressions run top to bottom, then they
 * are applied bottom-up; the result is bound to the name like the undecorated statement. */
bool exec_decorated(Interp *I, Node *n) {
    Node *t = n->as.deco.target;
    bool is_clan = t->kind == N_CLAN;
    Value v;
    if (!decorate(I, &n->as.deco.decorators, is_clan ? make_clan : make_func, t, &v)) return false;
    ROOT(I, v);
    bool ok = is_clan ? bind_decl_name(I, t, t->as.clan.name, t->as.clan.slot, v)
                      : bind_func_name(I, t, v);
    UNROOT(I, 1);
    return ok;
}


static bool exec_decl(Interp *I, Node *n) {
    NodeList *targets = &n->as.decl.targets;
    BindCtx c = {.decl = true, .fixed = n->as.decl.fixed};
    if (targets->count == 1 && targets->items[0]->kind == N_NAME) c.type = n->as.decl.type;
    if (!n->as.decl.value) { /* `cat x`: declared, no value yet */
        for (int i = 0; i < targets->count; i++)
            if (!bind_target(I, targets->items[i], V_UNDEF, &c)) return false;
        return true;
    }
    Value v;
    if (!eval_expr(I, n->as.decl.value, &v)) return false;
    ROOT(I, v);
    bool ok = targets->count == 1 ? bind_target(I, targets->items[0], v, &c)
                                  : unpack_targets(I, targets, v, &c);
    UNROOT(I, 1);
    return ok;
}

static bool exec_assign(Interp *I, Node *n) {
    NodeList *targets = &n->as.assign.targets;
    Value v;
    if (!eval_expr(I, n->as.assign.value, &v)) return false;
    ROOT(I, v);
    BindCtx c = {0};
    bool ok = targets->count == 1 ? bind_target(I, targets->items[0], v, &c)
                                  : unpack_targets(I, targets, v, &c);
    UNROOT(I, 1);
    return ok;
}

static int aug_base_op(int op) {
    switch (op) {
    case TOK_PLUS_EQUAL: return TOK_PLUS;
    case TOK_MINUS_EQUAL: return TOK_MINUS;
    case TOK_STAR_EQUAL: return TOK_STAR;
    case TOK_SLASH_EQUAL: return TOK_SLASH;
    case TOK_SLASH_SLASH_EQUAL: return TOK_SLASH_SLASH;
    case TOK_PERCENT_EQUAL: return TOK_PERCENT;
    case TOK_STAR_STAR_EQUAL: return TOK_STAR_STAR;
    case TOK_AMP_EQUAL: return TOK_AMP;
    case TOK_PIPE_EQUAL: return TOK_PIPE;
    case TOK_CARET_EQUAL: return TOK_CARET;
    case TOK_LESS_LESS_EQUAL: return TOK_LESS_LESS;
    case TOK_GREATER_GREATER_EQUAL: return TOK_GREATER_GREATER;
    default: return -1;
    }
}

/* `x[i] += v`: the base and index are evaluated once. */
static bool exec_aug_index(Interp *I, Node *n) {
    Node *target = n->as.bin.a;
    Value obj, idx, cur, rhs, res;
    int nr = 0;
    bool ok = eval_expr(I, target->as.index.obj, &obj);
    if (ok) {
        ROOT(I, obj);
        nr++;
        ok = eval_expr(I, target->as.index.index, &idx);
    }
    if (ok) {
        ROOT(I, idx);
        nr++;
        I->cur_node = target;
        ok = index_get(I, obj, idx, &cur);
    }
    if (ok) {
        ROOT(I, cur);
        nr++;
        if (n->as.bin.op == TOK_QUESTION_QUESTION_EQUAL) {
            if (!IS_VOID(cur)) ok = true;
            else {
                ok = eval_expr(I, n->as.bin.b, &rhs);
                if (ok) {
                    I->cur_node = target;
                    ok = index_set(I, obj, idx, rhs);
                }
            }
        } else {
            int op = aug_base_op(n->as.bin.op);
            if (op < 0) ok = unimpl(I, n, ast_op_text(n->as.bin.op));
            else ok = eval_expr(I, n->as.bin.b, &rhs);
            if (ok) {
                ROOT(I, rhs);
                nr++;
                I->cur_node = n;
                ok = arith(I, op, cur, rhs, &res);
                if (ok) {
                    I->cur_node = target;
                    ok = index_set(I, obj, idx, res);
                }
            }
        }
    }
    UNROOT(I, nr);
    return ok;
}

bool aug_attr_current(Interp *I, Node *target, Value obj, bool qq, Value *cur) {
    I->cur_node = target;
    const char *an = target->as.attr.attr;
    if (qq && IS_INSTANCE(obj) && clan_field(AS_INSTANCE(obj)->clan, an) &&
        !table_get_str(&AS_INSTANCE(obj)->fields, an, strlen(an), str_hash_bytes(an, strlen(an)))) {
        *cur = V_VOID; /* a declared field with no value yet counts as void */
        return true;
    }
    return attr_get(I, obj, an, cur);
}

/* `x.a += v`: the object is evaluated once. */
static bool exec_aug_attr(Interp *I, Node *n) {
    Node *target = n->as.bin.a;
    Value obj, cur, rhs, res;
    int nr = 0;
    bool ok = eval_expr(I, target->as.attr.obj, &obj);
    if (ok) {
        ROOT(I, obj);
        nr++;
        ok = aug_attr_current(I, target, obj, n->as.bin.op == TOK_QUESTION_QUESTION_EQUAL, &cur);
    }
    if (ok) {
        ROOT(I, cur);
        nr++;
        if (n->as.bin.op == TOK_QUESTION_QUESTION_EQUAL) {
            if (!IS_VOID(cur)) ok = true;
            else {
                ok = eval_expr(I, n->as.bin.b, &rhs);
                if (ok) {
                    I->cur_node = target;
                    ok = attr_set(I, obj, target->as.attr.attr, rhs);
                }
            }
        } else {
            int op = aug_base_op(n->as.bin.op);
            if (op < 0) ok = unimpl(I, n, ast_op_text(n->as.bin.op));
            else ok = eval_expr(I, n->as.bin.b, &rhs);
            if (ok) {
                ROOT(I, rhs);
                nr++;
                I->cur_node = n;
                ok = arith(I, op, cur, rhs, &res);
                if (ok) {
                    I->cur_node = target;
                    ok = attr_set(I, obj, target->as.attr.attr, res);
                }
            }
        }
    }
    UNROOT(I, nr);
    return ok;
}

static bool exec_aug_assign(Interp *I, Node *n) {
    Node *target = n->as.bin.a;
    if (target->kind == N_INDEX) return exec_aug_index(I, n);
    if (target->kind == N_ATTR) return exec_aug_attr(I, n);
    if (target->kind != N_NAME) return unimpl(I, target, "augmented assignment to this target");
    Value cur;
    if (!eval_read_name(I, target, &cur)) return false;
    BindCtx c = {0};
    if (n->as.bin.op == TOK_QUESTION_QUESTION_EQUAL) {
        if (!IS_VOID(cur)) return true;
        Value v;
        if (!eval_expr(I, n->as.bin.b, &v)) return false;
        ROOT(I, v);
        bool ok = eval_bind_name(I, target, v, &c);
        UNROOT(I, 1);
        return ok;
    }
    int op = aug_base_op(n->as.bin.op);
    if (op < 0) return unimpl(I, n, ast_op_text(n->as.bin.op));
    ROOT(I, cur);
    Value rhs, res;
    bool ok = eval_expr(I, n->as.bin.b, &rhs);
    if (ok) {
        ROOT(I, rhs);
        I->cur_node = n;
        ok = arith(I, op, cur, rhs, &res);
        if (ok) {
            ROOT(I, res);
            ok = eval_bind_name(I, target, res, &c);
            UNROOT(I, 1);
        }
        UNROOT(I, 1);
    }
    UNROOT(I, 1);
    return ok;
}

/* ---- loops ---- */

/* Runs one pass of a loop body. Returns true to keep looping. Otherwise
 * *res is what the loop returns (a labelled scratch/leap aimed at another
 * loop propagates with *label set). `own` = this loop's `named` label. */
static bool loop_pass(Interp *I, Node *body, Value *ret, const char *own, ExecStatus *res,
                      const char **label) {
    if (!NYA_POLL_INTERRUPT(I)) { /* Ctrl+C: the safe point of every loop iteration */
        *res = EXEC_ERROR;
        return false;
    }
    const char *jl = NULL;
    ExecStatus st = exec_stmt(I, body, ret, &jl);
    if (st == EXEC_OK) return true;
    if (st == EXEC_BREAK || st == EXEC_CONTINUE) {
        if (!jl || (own && strcmp(jl, own) == 0)) {
            if (st == EXEC_CONTINUE) return true;
            *res = EXEC_OK;
            return false;
        }
        if (label) *label = jl;
    }
    *res = st;
    return false;
}

static ExecStatus exec_while(Interp *I, Node *n, Value *ret, const char **label) {
    ExecStatus res = EXEC_OK;
    for (;;) {
        Value c;
        I->cur_node = n;
        if (!eval_expr(I, n->as.loop.cond, &c)) return EXEC_ERROR;
        if (value_truthy(c) == n->as.loop.until) return EXEC_OK;
        if (!loop_pass(I, n->as.loop.body, ret, n->as.loop.label, &res, label)) return res;
    }
}

bool repeat_count_check(Interp *I, Value c) {
    if (!IS_INT(c))
        return nya_raise(I, ERR_TYPE, "repeat needs a whole number, got %s.", value_type_name(c));
    if (c.as.i < 0)
        return nya_raise(I, ERR_VALUE, "repeat needs a number that isn't negative, got %lld.",
                         (long long)c.as.i);
    return true;
}

static ExecStatus exec_repeat(Interp *I, Node *n, Value *ret, const char **label) {
    ExecStatus res = EXEC_OK;
    if (!n->as.loop.cond) {
        for (;;)
            if (!loop_pass(I, n->as.loop.body, ret, n->as.loop.label, &res, label)) return res;
    }
    Value c;
    if (!eval_expr(I, n->as.loop.cond, &c)) return EXEC_ERROR;
    if (!repeat_count_check(I, c)) return EXEC_ERROR;
    for (int64_t i = 0; i < c.as.i; i++)
        if (!loop_pass(I, n->as.loop.body, ret, n->as.loop.label, &res, label)) return res;
    return EXEC_OK;
}

/* Ends a loop over `iter` with outcome `res`: closes an owned paused generator on an early
 * exit. A bring_back value is rooted meanwhile; a close error replaces a non-error outcome. */
static ExecStatus loop_end(Interp *I, Iter *iter, bool early, ExecStatus res, Value *ret) {
    bool rooted_ret = res == EXEC_RETURN && ret;
    if (rooted_ret) ROOT(I, *ret);
    bool ok = iter_end(I, iter, early);
    if (rooted_ret) UNROOT(I, 1);
    return ok ? res : EXEC_ERROR;
}

static ExecStatus exec_for(Interp *I, Node *n, Value *ret, const char **label) {
    NodeList *targets = &n->as.forl.targets;
    Node *body = n->as.forl.body;
    const char *own = n->as.forl.label;
    BindCtx c = {.create = true};
    Value it;
    if (!eval_expr(I, n->as.forl.iter, &it)) return EXEC_ERROR;
    Iter iter;
    if (!iter_begin(I, it, n->as.forl.iter, &iter)) return EXEC_ERROR;
    ExecStatus res = EXEC_OK;
    bool early = true;
    for (;;) {
        Value item;
        /* errors here (and in unpacking the targets) are at the iterable, not wherever the last
         * pass left I->cur_node */
        I->cur_node = n->as.forl.iter;
        int r = iter_next(I, &iter, &item);
        if (r < 0) res = EXEC_ERROR;
        if (r <= 0) {
            early = false;
            break;
        }
        ROOT(I, item);
        bool ok = targets->count == 1 ? bind_target(I, targets->items[0], item, &c)
                                      : unpack_targets(I, targets, item, &c);
        UNROOT(I, 1);
        if (!ok) { res = EXEC_ERROR; break; }
        if (!loop_pass(I, body, ret, own, &res, label)) break;
    }
    return loop_end(I, &iter, early, res, ret);
}

/* `drop from EXPR`: drops every item of an iterable (a temporary generator is closed if
 * this generator is closed meanwhile). */
static ExecStatus exec_drop_from(Interp *I, Node *n) {
    Value src;
    if (!eval_expr(I, n->as.ret.value, &src)) return EXEC_ERROR;
    Iter iter;
    if (!iter_begin(I, src, n->as.ret.value, &iter)) return EXEC_ERROR;
    ExecStatus res = EXEC_OK;
    bool early = true;
    for (;;) {
        Value item;
        int r = iter_next(I, &iter, &item);
        if (r <= 0) {
            early = false;
            if (r < 0) res = EXEC_ERROR;
            break;
        }
        if (!gen_drop(I, item)) {
            res = EXEC_ERROR;
            break;
        }
    }
    return loop_end(I, &iter, early, res, NULL);
}

/* ---- shoo ---- */

bool shoo_slot(Interp *I, Node *n, Value *slot) {
    I->cur_node = n;
    if (IS_UNDEF(*slot)) return nya_raise(I, ERR_NAME, "'%s' has no value to remove.", n->as.name.name);
    *slot = V_UNDEF;
    return true;
}

bool shoo_name(Interp *I, Node *n) {
    const char *name = n->as.name.name;
    I->cur_node = n;
    if (n->as.name.depth >= 0)
        return shoo_slot(I, n, &env_at(I, n->as.name.depth)->slots[n->as.name.slot]);
    if (!global_ref(&I->module->globals, name))
        return nya_raise(I, ERR_NAME, "'%s' has no value to remove.", name);
    if (I->module->nfixed && global_ref(&I->module->global_fixed, name))
        return nya_raise(I, ERR_TYPE, "'%s' is fixed and can't be removed.", name);
    ObjStr *key = str_intern(I, name, strlen(name));
    bool found;
    if (!table_delete(I, &I->module->globals, V_OBJ(key), &found)) return false;
    set_flag_table(I, &I->module->global_types, key, false, V_VOID);
    sync_flag_counts(I->module);
    return true;
}

static bool exec_shoo(Interp *I, Node *n) {
    NodeList *ts = &n->as.names.names;
    for (int i = 0; i < ts->count; i++) {
        Node *t = ts->items[i];
        if (!(t->kind == N_NAME ? shoo_name(I, t) : shoo_postfix(I, t))) return false;
    }
    return true;
}

/* ---- with: enter/leave protocol ---- */

/* Looks up method `name` on v (value clan or user clan chain). */
bool eval_with_method(Interp *I, Value v, const char *name, Value *out) {
    if (attr_get(I, v, name, out)) return true;
    if (I->error_kind != ERR_ATTRIBUTE) return false;
    return nya_raise(I, ERR_TYPE,
                     "Can't use a value of type %s with 'with': it needs enter() and leave() methods (no %s() found).",
                     value_type_name(v), name);
}

/* Runs items idx.. then the body. Each entered item is left on the way out, in
 * reverse order, whatever the outcome; leave() gets the pending error or void,
 * and an error from leave() only counts when no other error is pending. */
static ExecStatus with_item(Interp *I, Node *n, int idx, Value *ret, const char **label) {
    NodeList *items = &n->as.with.items;
    if (idx >= items->count) return exec_stmt(I, n->as.with.body, ret, label);
    Node *expr = items->items[idx], *target = items->items[idx + 1];
    Value v, enter, leave, entered;
    if (!eval_expr(I, expr, &v)) return EXEC_ERROR;
    ROOT(I, v);
    if (!eval_with_method(I, v, "enter", &enter)) {
        UNROOT(I, 1);
        return EXEC_ERROR;
    }
    ROOT(I, enter);
    if (!eval_with_method(I, v, "leave", &leave)) {
        UNROOT(I, 2);
        return EXEC_ERROR;
    }
    ROOT(I, leave);
    I->cur_node = expr;
    if (!call_value(I, enter, 0, NULL, NULL, &entered)) {
        UNROOT(I, 3);
        return EXEC_ERROR;
    }
    ROOT(I, entered);
    bool ok = true;
    if (target) {
        BindCtx bc = {.create = true};
        ok = bind_target(I, target, entered, &bc);
    }
    ExecStatus st = ok ? with_item(I, n, idx + 2, ret, label) : EXEC_ERROR;

    ParkedError pk;
    bool parked = st == EXEC_ERROR, rooted_ret = st == EXEC_RETURN;
    Value arg = V_VOID, r;
    if (parked) {
        error_park(I, &pk);
        /* the close/exit/interrupt signals are not errors: leave() gets void, not the exit code */
        arg = ERR_IS_SIGNAL(pk.kind) ? V_VOID : pk.error;
    } else if (rooted_ret) {
        ROOT(I, *ret);
    }
    I->cur_node = expr;
    bool lok = call_value(I, leave, 1, &arg, NULL, &r);
    if (parked && !lok && error_new_wins(I, &pk)) { /* a real error beats the close/exit signal; an interrupt drops the new one */
        error_drop(I, &pk);
    } else if (parked) {
        error_unpark(I, &pk); /* the pending error wins over one from leave() */
    } else {
        if (rooted_ret) UNROOT(I, 1);
        if (!lok) st = EXEC_ERROR;
    }
    UNROOT(I, 4);
    return st;
}

/* ---- investigate / catch / always, hiss, insist ---- */

/* The first catch clause that takes the pending error, run on it. The pending
 * error is parked (rooted) while the catch types are evaluated. */
static ExecStatus run_catches(Interp *I, Node *n, Value *ret, const char **label) {
    NodeList *cs = &n->as.try_.catches;
    ParkedError pk;
    error_park(I, &pk);
    Value err = pk.error;
    Node *hit = NULL;
    for (int i = 0; i < cs->count && !hit; i++) {
        Node *c = cs->items[i];
        bool m = c->as.catch_.type == NULL;
        if (!m && !catch_matches(I, c->as.catch_.type, err, &m)) {
            error_drop(I, &pk); /* the error from the catch type replaces it */
            return EXEC_ERROR;
        }
        if (m) hit = c;
    }
    if (!hit) {
        error_unpark(I, &pk);
        return EXEC_ERROR;
    }
    /* pk stays alive (rooting err, keeping the original position and
     * traceback) for the catch body so a bare hiss can restore them. */
    ExecStatus st = EXEC_OK;
    if (hit->as.catch_.name) {
        Node nm = {0}; /* the `as` name, bound like any other name in this scope */
        nm.kind = N_NAME;
        nm.line = hit->line;
        nm.col = hit->col;
        nm.span = hit->span;
        nm.as.name.name = hit->as.catch_.name;
        nm.as.name.depth = hit->as.catch_.slot >= 0 ? 0 : -1;
        nm.as.name.slot = hit->as.catch_.slot;
        BindCtx bc = {.create = true};
        if (!bind_target(I, &nm, err, &bc)) st = EXEC_ERROR;
        I->cur_node = hit; /* nm is a stack local: never leave it dangling */
    }
    if (st == EXEC_OK) {
        Value saved = I->handling;
        ParkedError *saved_pk = I->handling_pk;
        I->handling = err;
        I->handling_pk = &pk;
        st = exec_stmt(I, hit->as.catch_.body, ret, label);
        I->handling = saved;
        I->handling_pk = saved_pk;
    }
    error_drop(I, &pk);
    return st;
}

/* Runs the always block after the body/catch outcome `st`. Its own
 * non-normal outcome (error, bring_back, scratch, leap) replaces the pending one, except while an
 * ERR_INTERRUPT unwinds (it always continues, errors.h). */
static ExecStatus run_always(Interp *I, Node *n, ExecStatus st, Value *ret, const char **label) {
    ParkedError pk;
    bool parked = st == EXEC_ERROR, rooted_ret = st == EXEC_RETURN;
    if (parked) error_park(I, &pk);
    else if (rooted_ret) ROOT(I, *ret);
    Value r2 = V_VOID;
    const char *l2 = NULL;
    ExecStatus st2 = exec_stmt(I, n->as.try_.always, &r2, &l2);
    if (st2 == EXEC_OK) {
        if (parked) error_unpark(I, &pk);
        else if (rooted_ret) UNROOT(I, 1);
        return st;
    }
    if (parked && (pk.kind == ERR_INTERRUPT || /* the interrupt continues: nothing in always stops it */
                   (st2 == EXEC_ERROR && pk.kind == ERR_EXIT && /* nor does a cancel or Ctrl+C stop an exit */
                    (I->error_kind == ERR_INTERRUPT || I->error_kind == ERR_CANCEL)))) {
        error_unpark(I, &pk); /* (drops the new error, if any) */
        return st;
    }
    if (parked) error_drop(I, &pk);
    else if (rooted_ret) UNROOT(I, 1);
    *ret = r2;
    if (label) *label = l2;
    return st2;
}

static ExecStatus exec_try(Interp *I, Node *n, Value *ret, const char **label) {
    ExecStatus st = exec_stmt(I, n->as.try_.body, ret, label);
    if (st == EXEC_ERROR && n->as.try_.catches.count > 0 && !ERR_IS_SIGNAL(I->error_kind))
        st = run_catches(I, n, ret, label);
    return n->as.try_.always ? run_always(I, n, st, ret, label) : st;
}

bool hiss_bare(Interp *I, Node *n) {
    I->cur_node = n;
    if (I->handling_pk) return nya_rethrow(I, I->handling_pk);
    return nya_throw(I, I->handling);
}

bool hiss_value(Interp *I, Node *n, Value v) {
    I->cur_node = n;
    if (IS_INSTANCE(v) && clan_is_error(I, AS_INSTANCE(v)->clan)) return nya_throw(I, v);
    if (IS_CLAN(v) && clan_is_error(I, AS_CLAN(v))) {
        nya_raise(I, ERR_TYPE, "You can only hiss an error, and %s is the type, not an error.",
                  AS_CLAN(v)->name->chars);
        nya_hint(I, "Add parentheses to make one: hiss %s(\"...\").", AS_CLAN(v)->name->chars);
        return false;
    }
    return nya_raise(I, ERR_TYPE, "You can only hiss an error, like hiss ValueError(\"\xE2\x80\xA6\").");
}

static bool exec_hiss(Interp *I, Node *n) {
    if (!n->as.ret.value) return hiss_bare(I, n);
    Value v;
    if (!eval_expr(I, n->as.ret.value, &v)) return false;
    return hiss_value(I, n, v);
}

/* Source text of an insist condition: from after `insist` to a top-level
 * comma, comment or the end of the line. */
static void insist_text(Interp *I, Node *n, Buf *out) {
    const char *s = I->cur_src, *end = s + I->cur_src_len;
    for (int line = 1; line < n->line && s < end; s++)
        if (*s == '\n') line++;
    for (int col = 1; col < n->col && s < end; col++) {
        s++;
        while (s < end && ((unsigned char)*s & 0xC0) == 0x80) s++;
    }
    s += 6; /* "insist" */
    while (s < end && (*s == ' ' || *s == '\t')) s++;
    const char *e = s;
    int depth = 0;
    char q = 0;
    for (; e < end && *e != '\n' && *e != '\r'; e++) {
        if (q) {
            if (*e == '\\' && e + 1 < end) e++;
            else if (*e == q) q = 0;
        } else if (*e == '"' || *e == '\'') q = *e;
        else if (*e == '(' || *e == '[' || *e == '{') depth++;
        else if (*e == ')' || *e == ']' || *e == '}') depth--;
        else if (depth == 0 && (*e == ',' || *e == '#')) break;
    }
    while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--;
    if (e > s) buf_append(out, s, (size_t)(e - s));
}

bool insist_fail(Interp *I, Node *n, const Value *msg) {
    Buf b;
    buf_init(&b);
    if (msg) {
        if (!value_str(I, *msg, &b)) {
            buf_free(&b);
            return false;
        }
    } else {
        Buf t;
        buf_init(&t);
        insist_text(I, n, &t);
        if (t.len) buf_appendf(&b, "Insist failed: %.*s", (int)t.len, t.data);
        else buf_appendf(&b, "Insist failed.");
        buf_free(&t);
    }
    I->cur_node = n;
    nya_raise(I, ERR_INSIST, "%.*s", (int)b.len, b.data ? b.data : "");
    buf_free(&b);
    return false;
}

static bool exec_insist(Interp *I, Node *n) {
    Value c, m = V_VOID;
    if (!eval_expr(I, n->as.insist.cond, &c)) return false;
    if (value_truthy(c)) return true;
    if (n->as.insist.msg && !eval_expr(I, n->as.insist.msg, &m)) return false;
    return insist_fail(I, n, n->as.insist.msg ? &m : NULL);
}

void expr_stmt_done(Value v) {
    if (IS_ZOOM(v) && AS_ZOOM(v)->state == ZOOM_NEW) { /* forgot wait_for */
        const char *nm = AS_ZOOM(v)->fn->decl->as.func.name;
        fflush(stdout);
        fprintf(stderr, "Warning: %s(...) makes a zoom call but nothing runs it. Did you mean wait_for %s(...)?\n", nm, nm);
    }
}

ExecStatus exec_stmt(Interp *I, Node *n, Value *ret, const char **label) {
    for (;;) { /* loops only to walk an if/elif chain without recursion */
        I->cur_node = n;
#ifdef NYA_FUZZ
        if (!fuzz_step(I)) return EXEC_ERROR;
#endif
        if (stack_low(I)) {
            recursion_error(I);
            return EXEC_ERROR;
        }
        switch (n->kind) {
        case N_PROGRAM:
        case N_BLOCK: {
            NodeList *s = &n->as.block.stmts;
            for (int i = 0; i < s->count; i++) {
                ExecStatus st = exec_stmt(I, s->items[i], ret, label);
                if (st != EXEC_OK) return st;
            }
            return EXEC_OK;
        }
        case N_EXPR_STMT: {
            Value v;
            if (!eval_expr(I, n->as.ret.value, &v)) return EXEC_ERROR;
            expr_stmt_done(v);
            return EXEC_OK;
        }
        case N_DECL: return exec_decl(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_ASSIGN: return exec_assign(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_AUG_ASSIGN: return exec_aug_assign(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_WHILE: return exec_while(I, n, ret, label);
        case N_REPEAT: return exec_repeat(I, n, ret, label);
        case N_FOR: return exec_for(I, n, ret, label);
        case N_SCRATCH:
        case N_LEAP:
            if (label) *label = n->as.jump.label;
            return n->kind == N_SCRATCH ? EXEC_BREAK : EXEC_CONTINUE;
        case N_RETURN:
            if (!n->as.ret.value) {
                *ret = V_VOID;
                return EXEC_RETURN;
            }
            if (!eval_expr(I, n->as.ret.value, ret)) return EXEC_ERROR;
            return EXEC_RETURN;
        case N_FUNC: return exec_func(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_CLAN: return exec_clan(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_BREED: return exec_breed(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_DECORATED: return exec_decorated(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_SHOO: return exec_shoo(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_TRY: return exec_try(I, n, ret, label);
        case N_WITH: return with_item(I, n, 0, ret, label);
        case N_HISS: return exec_hiss(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_INSIST: return exec_insist(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_DROP_FROM: return exec_drop_from(I, n);
        case N_MATCH: return exec_match(I, n, ret, label);
        case N_ADOPT: return module_adopt(I, n) ? EXEC_OK : EXEC_ERROR;
        case N_DROP: {
            Value dv;
            if (!eval_expr(I, n->as.ret.value, &dv)) return EXEC_ERROR;
            return gen_drop(I, dv) ? EXEC_OK : EXEC_ERROR;
        }
        case N_DEFER:
            defer_push(I, n->as.ret.value);
            return EXEC_OK;
        case N_NAP:
        case N_PRIDE:
        case N_OUTER: return EXEC_OK; /* the resolver already used pride/outer */
        case N_IF: {
            Value c;
            if (!eval_expr(I, n->as.cond.cond, &c)) return EXEC_ERROR;
            if (value_truthy(c) != n->as.cond.negate) return exec_stmt(I, n->as.cond.then, ret, label);
            Node *els = n->as.cond.els;
            if (!els) return EXEC_OK;
            if (els->kind == N_IF) {
                n = els;
                continue;
            }
            return exec_stmt(I, els, ret, label);
        }
        default:
            unimpl(I, n, feature_name(n));
            return EXEC_ERROR;
        }
    }
}

/* ---- match captures (match.c) ---- */

/* Binds a pattern capture (`name` at depth/slot, as annotated by the resolver) like a plain
 * assignment that may create a module global. v is rooted by the caller. */
bool bind_capture(Interp *I, const Node *at, const char *name, int depth, int slot, Value v) {
    Node tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.kind = N_NAME;
    tmp.line = at->line;
    tmp.col = at->col;
    tmp.span = at->span;
    tmp.as.name.name = name;
    tmp.as.name.depth = depth;
    tmp.as.name.slot = slot;
    BindCtx c = {.create = true};
    Node *saved = I->cur_node;
    bool ok = eval_bind_name(I, &tmp, v, &c);
    I->cur_node = ok ? saved : (Node *)at; /* never leave a pointer to the stack node */
    return ok;
}

/* Binds a module-level name like `cat` (create or rebind; a `fixed` name refuses). Used by
 * `adopt`. `at` is the node errors are positioned at. */
bool bind_global_name(Interp *I, Node *at, const char *name, Value v) {
    return bind_decl_name(I, at, name, -1, v);
}
