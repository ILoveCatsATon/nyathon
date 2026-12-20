/* Running `match`: patterns against values.
 *
 * Captures are collected while a pattern is tried (a rooted list of node, value pairs, so a
 * half-matched alternative can be rolled back) and bound together once the whole pattern has
 * matched, before the guard runs. Patterns can run user code (`==`, hooks, properties), so every
 * value held across such a call is rooted and container items are re-read. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ast.h"
#include "breed.h"
#include "buf.h"
#include "call.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "match.h"
#include "object.h"
#include "table.h"
#include "types.h"

typedef struct { Interp *I; ObjList *caps; } Ctx;

static bool mp(Ctx *c, Node *pat, Value v, bool *m);

/* Raises `kind` at `at` with a printf-style text; always false. */
static bool fail(Interp *I, Node *at, int kind, const char *fmt, ...) {
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    I->cur_node = at;
    return nya_raise(I, kind, "%s", msg);
}

static void cap_push(Interp *I, ObjList *caps, Node *at, Value v) {
    ROOT(I, v);
    list_push(I, caps, V_INT((int64_t)(intptr_t)at));
    list_push(I, caps, v);
    UNROOT(I, 1);
}

/* Reads an attribute; a missing one is "not found", any other error propagates. */
static bool read_attr(Interp *I, Value v, const char *name, Value *out, bool *found) {
    *found = true;
    if (attr_get(I, v, name, out)) return true;
    if (I->error_kind != ERR_ATTRIBUTE) return false;
    ParkedError pk;
    error_park(I, &pk);
    error_drop(I, &pk);
    *found = false;
    return true;
}

/* ---- ranges ---- */

static bool is_num(Value v) { return IS_INT(v) || IS_FLOAT(v); }
static double as_dbl(Value v) { return IS_INT(v) ? (double)v.as.i : v.as.f; }

/* Whole numbers follow the range rules (`x in a..b by s`); when a float is involved the value
 * must lie between the bounds (an explicit step also needs it on the step grid), so 2.5 matches
 * 1..9. */
static bool mp_range(Ctx *c, Node *pat, Value v, bool *m) {
    Interp *I = c->I;
    Node *r = pat->as.ret.value;
    *m = false;
    Value b[3] = {V_VOID, V_VOID, V_VOID};
    Node *src[3] = {r->as.range.start, r->as.range.end, r->as.range.step};
    int rooted = 0;
    bool ok = true;
    for (int i = 0; i < 3 && ok; i++) {
        if (!src[i]) continue;
        I->cur_node = pat;
        if (!(ok = eval_expr(I, src[i], &b[i]))) break;
        ROOT(I, b[i]);
        rooted++;
        if (!is_num(b[i]))
            ok = fail(I, pat, ERR_TYPE, "Range pattern bounds must be numbers, got %s.",
                      value_type_name(b[i]));
    }
    if (ok && is_num(v)) {
        bool excl = r->as.range.exclusive, has_step = src[2] != NULL;
        if (has_step && as_dbl(b[2]) == 0.0) {
            ok = fail(I, pat, ERR_VALUE, "A range step can't be 0.");
        } else if (IS_INT(v) && IS_INT(b[0]) && IS_INT(b[1]) && (!has_step || IS_INT(b[2]))) {
            __extension__ typedef __int128 i128;
            i128 x = v.as.i, a = b[0].as.i, e = b[1].as.i, s = has_step ? b[2].as.i : (a <= e ? 1 : -1);
            if (s > 0) *m = x >= a && (excl ? x < e : x <= e) && (x - a) % s == 0;
            else *m = x <= a && (excl ? x > e : x >= e) && (a - x) % (-s) == 0;
        } else {
            double x = as_dbl(v), a = as_dbl(b[0]), e = as_dbl(b[1]), s = has_step ? as_dbl(b[2]) : (a <= e ? 1.0 : -1.0);
            if (s > 0) *m = x >= a && (excl ? x < e : x <= e);
            else *m = x <= a && (excl ? x > e : x >= e);
            if (*m && has_step) *m = fmod(x - a, s) == 0.0;
        }
    }
    UNROOT(I, rooted);
    return ok;
}

/* ---- sequences and dicts ---- */

static bool mp_seq(Ctx *c, Node *pat, Value v, bool *m) {
    Interp *I = c->I;
    *m = false;
    Value tv;
    if (IS_TUPLE(v)) {
        tv = v;
    } else if (IS_LIST(v)) {
        int n = AS_LIST(v)->count;
        ObjTuple *s = tuple_new(I, n); /* a snapshot: user code can't change it under us */
        for (int i = 0; i < n && i < AS_LIST(v)->count; i++) s->items[i] = AS_LIST(v)->items[i];
        tv = V_OBJ(s);
    } else {
        return true;
    }
    ROOT(I, tv);
    NodeList *ps = &pat->as.list.items;
    int n = ps->count, star = -1, len = AS_TUPLE(tv)->count;
    for (int i = 0; i < n; i++)
        if (ps->items[i]->kind == N_PAT_STAR) star = i;
    bool ok = true, fits = star < 0 ? len == n : len >= n - 1;
    for (int i = 0; ok && fits && i < n; i++) {
        Node *p = ps->items[i];
        if (i == star) {
            if (!p->as.name.name) continue;
            int from = star, to = len - (n - 1 - star);
            ObjList *rest = list_new(I, to > from ? to - from : 0);
            ROOT(I, V_OBJ(rest));
            for (int k = from; k < to; k++) list_push(I, rest, AS_TUPLE(tv)->items[k]);
            cap_push(I, c->caps, p, V_OBJ(rest));
            UNROOT(I, 1);
            continue;
        }
        int idx = star < 0 || i < star ? i : len - (n - i);
        Value item = AS_TUPLE(tv)->items[idx];
        ROOT(I, item);
        bool mm;
        ok = mp(c, p, item, &mm);
        UNROOT(I, 1);
        if (ok && !mm) fits = false;
    }
    *m = ok && fits;
    UNROOT(I, 1);
    return ok;
}

static bool mp_dict(Ctx *c, Node *pat, Value v, bool *m) {
    Interp *I = c->I;
    *m = false;
    if (!IS_DICT(v)) return true;
    NodeList *ps = &pat->as.list.items;
    for (int i = 0; i + 1 < ps->count; i += 2) {
        Value key, val;
        I->cur_node = pat;
        if (!eval_expr(I, ps->items[i], &key)) return false;
        ROOT(I, key);
        bool found;
        bool ok = table_get(I, &AS_DICT(v)->t, key, &val, &found);
        UNROOT(I, 1);
        if (!ok) return false;
        if (!found) return true;
        ROOT(I, val);
        bool mm;
        ok = mp(c, ps->items[i + 1], val, &mm);
        UNROOT(I, 1);
        if (!ok) return false;
        if (!mm) return true;
    }
    *m = true;
    return true;
}

/* ---- Name(...) patterns ---- */

typedef enum { SRC_ATTRS, SRC_SELF, SRC_PAYLOAD } SubSource;

/* Matches the positional and named sub-patterns of `pat`: attributes of v (positional ones
 * by the declared field order, `message` for Error clans without fields), v itself (type
 * pattern), or the payload fields of the breed value v. */
static bool sub_patterns(Ctx *c, Node *pat, Value v, SubSource src, const ClanField *fields,
                         int nfields, const BreedVariant *bv, bool *m) {
    Interp *I = c->I;
    NodeList *args = &pat->as.patcls.args, *kws = &pat->as.patcls.kwargs;
    *m = false;
    for (int i = 0; i < args->count + kws->count; i++) {
        bool named = i >= args->count;
        Node *sub = named ? kws->items[i - args->count]->as.kwarg.value : args->items[i];
        const char *nm = named ? kws->items[i - args->count]->as.kwarg.name : NULL;
        Value x = V_VOID;
        bool found = true;
        if (src == SRC_SELF && !named) {
            x = v;
        } else if (src == SRC_PAYLOAD) {
            ObjVariant *vv = AS_VARIANT(v);
            int k = named ? -1 : i;
            for (int j = 0; named && j < bv->nfields; j++)
                if (strcmp(bv->field_names[j]->chars, nm) == 0) k = j;
            if (k < 0 || k >= vv->nfields) found = false;
            else x = vv->fields[k];
        } else {
            const char *an = named ? nm : (nfields > 0 ? fields[i].name->chars : "message");
            if (!read_attr(I, v, an, &x, &found)) return false;
        }
        if (!found) return true;
        ROOT(I, x);
        bool mm;
        bool ok = mp(c, sub, x, &mm);
        UNROOT(I, 1);
        if (!ok) return false;
        if (!mm) return true;
    }
    *m = true;
    return true;
}

static bool mp_class_with(Ctx *c, Node *pat, Value cv, Value v, bool *m) {
    Interp *I = c->I;
    NodeList *args = &pat->as.patcls.args, *kws = &pat->as.patcls.kwargs;
    *m = false;
    if (IS_CLAN(cv)) {
        ObjClan *k = AS_CLAN(cv);
        const char *nm = k->name->chars;
        if (k->builtin_type >= 0) {
            if (args->count > 1)
                return fail(I, pat, ERR_TYPE, "A type pattern like int(n) takes one pattern, got %d.",
                            args->count);
            if (!value_is_instance(k, v)) return true;
            return sub_patterns(c, pat, v, SRC_SELF, NULL, 0, NULL, m);
        }
        int nf = k->nfields > 0 ? k->nfields : (clan_is_error(I, k) ? 1 : 0);
        if (args->count > 0 && nf == 0)
            return fail(I, pat, ERR_TYPE,
                        "%s has no declared fields, so its pattern needs names, like %s(name: n).", nm, nm);
        if (args->count > nf)
            return fail(I, pat, ERR_TYPE, "%s has %d field%s, but the pattern lists %d.", nm, nf,
                        nf == 1 ? "" : "s", args->count);
        for (int i = 0; i < kws->count; i++)
            for (int j = 0; j < args->count; j++) {
                const char *fn = k->nfields > 0 ? k->fields[j].name->chars : "message";
                if (strcmp(fn, kws->items[i]->as.kwarg.name) == 0)
                    return fail(I, pat, ERR_TYPE,
                                "The pattern gives '%s' twice (by position and by name).", fn);
            }
        if (!value_is_instance(k, v)) return true;
        return sub_patterns(c, pat, v, SRC_ATTRS, k->fields, k->nfields, NULL, m);
    }
    if (IS_VARIANT(cv)) {
        ObjVariant *cvv = AS_VARIANT(cv);
        Buf qn;
        buf_init(&qn);
        variant_qualified_name(cvv, &qn);
        const BreedVariant *bv = &cvv->breed->variants[cvv->index];
        bool ok;
        if (!cvv->is_ctor && cvv->nfields == 0) {
            ok = fail(I, pat, ERR_TYPE, "%s has no fields; write case %s without parentheses.",
                      qn.data, qn.data);
        } else if (!cvv->is_ctor) {
            ok = fail(I, pat, ERR_TYPE, "case C(...) needs a clan, a type or a breed variant, got %s.",
                      value_type_name(cv));
        } else {
            /* checked whenever the case is tried, whatever the subject is */
            int np = args->count, nf = bv->nfields;
            ok = true;
            if (np > 0 && (np > nf || (np < nf && kws->count == 0)))
                ok = fail(I, pat, ERR_TYPE, "%s has %d field%s, but the pattern lists %d.", qn.data, nf,
                          nf == 1 ? "" : "s", np);
            for (int i = 0; ok && i < kws->count; i++) {
                const char *fname = kws->items[i]->as.kwarg.name;
                bool known = false;
                for (int j = 0; j < nf; j++)
                    if (strcmp(bv->field_names[j]->chars, fname) == 0) known = true;
                if (!known) ok = fail(I, pat, ERR_TYPE, "%s has no field '%s'.", qn.data, fname);
                for (int j = 0; ok && known && j < np; j++)
                    if (strcmp(bv->field_names[j]->chars, fname) == 0)
                        ok = fail(I, pat, ERR_TYPE, "The pattern gives '%s' twice (by position and by name).", fname);
            }
            if (ok) {
                if (IS_VARIANT(v) && !AS_VARIANT(v)->is_ctor && AS_VARIANT(v)->breed == cvv->breed &&
                    AS_VARIANT(v)->index == cvv->index)
                    ok = sub_patterns(c, pat, v, SRC_PAYLOAD, NULL, 0, bv, m);
            }
        }
        buf_free(&qn);
        return ok;
    }
    return fail(I, pat, ERR_TYPE, "case C(...) needs a clan, a type or a breed variant, got %s.",
                value_type_name(cv));
}

static bool mp_class(Ctx *c, Node *pat, Value v, bool *m) {
    Interp *I = c->I;
    Value cv;
    *m = false;
    I->cur_node = pat;
    if (!eval_expr(I, pat->as.patcls.cls, &cv)) return false;
    ROOT(I, cv);
    bool ok = mp_class_with(c, pat, cv, v, m);
    UNROOT(I, 1);
    return ok;
}

/* ---- the pattern walker ---- */

static bool mp_value(Ctx *c, Node *pat, Value v, bool *m) {
    Interp *I = c->I;
    Value pv;
    *m = false;
    I->cur_node = pat;
    if (!eval_expr(I, pat->as.ret.value, &pv)) return false;
    ROOT(I, pv);
    bool ok = true;
    if (IS_VARIANT(pv) && AS_VARIANT(pv)->is_ctor) {
        Buf qn;
        buf_init(&qn);
        variant_qualified_name(AS_VARIANT(pv), &qn);
        ok = fail(I, pat, ERR_TYPE, "%s carries values: write case %s(r) or %s(_).", qn.data, qn.data,
                  qn.data);
        buf_free(&qn);
    } else {
        ok = value_equal(I, v, pv, m);
    }
    UNROOT(I, 1);
    return ok;
}

static bool mp(Ctx *c, Node *pat, Value v, bool *m) {
    Interp *I = c->I;
    *m = false;
    switch (pat->kind) {
    case N_PAT_WILD: *m = true; return true;
    case N_PAT_CAPTURE:
        cap_push(I, c->caps, pat, v);
        *m = true;
        return true;
    case N_PAT_AS: {
        if (!mp(c, pat->as.pas.pattern, v, m)) return false;
        if (*m) cap_push(I, c->caps, pat, v);
        return true;
    }
    case N_PAT_VALUE: return mp_value(c, pat, v, m);
    case N_PAT_RANGE: return mp_range(c, pat, v, m);
    case N_PAT_OR: {
        int saved = c->caps->count;
        for (int i = 0; i < pat->as.list.items.count; i++) {
            if (!mp(c, pat->as.list.items.items[i], v, m)) return false;
            if (*m) return true;
            c->caps->count = saved; /* forget what a failed alternative captured */
        }
        return true;
    }
    case N_PAT_SEQ: return mp_seq(c, pat, v, m);
    case N_PAT_DICT: return mp_dict(c, pat, v, m);
    case N_PAT_CLASS: return mp_class(c, pat, v, m);
    default:
        NYA_ASSERT(!"unexpected pattern node");
        return false;
    }
}

static bool bind_all(Interp *I, ObjList *caps) {
    for (int i = 0; i + 1 < caps->count; i += 2) {
        Node *at = (Node *)(intptr_t)caps->items[i].as.i;
        Value v = caps->items[i + 1];
        bool ok;
        if (at->kind == N_PAT_AS)
            ok = bind_capture(I, at, at->as.pas.name, at->as.pas.depth, at->as.pas.slot, v);
        else
            ok = bind_capture(I, at, at->as.name.name, at->as.name.depth, at->as.name.slot, v);
        if (!ok) return false;
    }
    return true;
}

bool match_pattern(Interp *I, Node *pat, Value v, bool *matched) {
    Ctx c = {I, list_new(I, 8)};
    ROOT(I, V_OBJ(c.caps));
    bool ok = mp(&c, pat, v, matched);
    if (ok && *matched) ok = bind_all(I, c.caps);
    UNROOT(I, 1);
    if (!ok) *matched = false;
    return ok;
}

/* ---- match statements and expressions ---- */

bool match_no_case(Interp *I, Node *n, Value subj) {
    Buf b;
    buf_init(&b);
    I->cur_node = n;
    if (value_brief(I, subj, &b)) fail(I, n, ERR_MATCH, "No case matched %s.", b.data ? b.data : "");
    buf_free(&b);
    return false;
}

static ExecStatus run_match(Interp *I, Node *n, Value *ret, const char **label, Value *out) {
    bool want = n->as.match.is_expr;
    Value subj;
    if (!eval_expr(I, n->as.match.subject, &subj)) return EXEC_ERROR;
    ROOT(I, subj);
    ExecStatus st = EXEC_OK;
    bool chosen = false;
    NodeList *cases = &n->as.match.cases;
    for (int i = 0; i < cases->count && !chosen; i++) {
        Node *cs = cases->items[i];
        bool matched;
        if (!match_pattern(I, cs->as.case_.pattern, subj, &matched)) {
            st = EXEC_ERROR;
            break;
        }
        if (!matched) continue;
        if (cs->as.case_.guard) {
            Value g;
            if (!eval_expr(I, cs->as.case_.guard, &g)) {
                st = EXEC_ERROR;
                break;
            }
            if (!value_truthy(g)) continue;
        }
        chosen = true;
        if (cs->as.case_.arrow) {
            Value r;
            if (!eval_expr(I, cs->as.case_.body, &r)) st = EXEC_ERROR;
            else if (want) *out = r;
        } else {
            st = exec_stmt(I, cs->as.case_.body, ret, label);
        }
    }
    if (st == EXEC_OK && !chosen && want) {
        match_no_case(I, n, subj);
        st = EXEC_ERROR;
    }
    UNROOT(I, 1);
    return st;
}

ExecStatus exec_match(Interp *I, Node *n, Value *ret, const char **label) {
    Value ignored = V_VOID;
    return run_match(I, n, ret, label, &ignored);
}

bool eval_match(Interp *I, Node *n, Value *out) {
    const char *label = NULL;
    Value ret = V_VOID;
    *out = V_VOID;
    return run_match(I, n, &ret, &label, out) == EXEC_OK;
}
