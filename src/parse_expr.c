/* Expression parser (design section 5 grammar, section 6 precedence).
 *
 * Levels 1-6 (lambda, walrus, ternary, or, and, not) are small recursive
 * functions; levels 7-16 (comparison .. `* / // %`) are one Pratt loop over
 * binding levels; 17-20 (unary, `**`, wait_for, postfix) are recursive again.
 *
 * Desugaring done here:
 *   x |> f          -> Call f [x]
 *   x |> f(a, _)    -> Call f [a, x]   (`_` as a whole argument; one at most)
 *   x |> f(a)       -> Call f [x, a]
 *   x |> (f(a))     -> Call (Call f [a]) [x]   (a grouped call is a value)
 *   "a {x:spec}"    -> Template [String "a ", Binary f (x, String "spec")]
 *   "{x=}"          -> Template [String "x=", Binary f= (x)]
 *
 * Stack safety: every recursion cycle passes a p_enter (PARSE_MAX_NEST), and
 * every left-deep chain loop a p_chain_link (PARSE_MAX_CHAIN).
 */
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"
#include "parser_internal.h"

/* Pratt binding levels (design section 6 numbering). */
enum {
    L_NONE = 0,
    L_COMPARE = 7, L_PIPE, L_COALESCE, L_RANGE, L_BITOR, L_BITXOR, L_BITAND,
    L_SHIFT, L_SUM, L_TERM
};

static Node *parse_bin(Parser *p, int min_level);
static Node *parse_unary(Parser *p);
static Node *parse_atom(Parser *p);
static Node *parse_string(Parser *p, const Token *t, int tok_index);

static const char *const GENEXP_PARENS_MSG =
    "A generator expression needs its own parentheses here, like f((x for x in xs), 1).";
const char *const CAT_NAME_MSG =
    "'cat' is a keyword, so it can't be a variable name. Try 'kitty'.";
static const char *const BRACE_HINT =
    "To write a literal brace use {{ or }}, or use a raw string r\"...\".";

static bool at_list_end(const Parser *p) {
    if (p->end_tok >= 0 && p->pos >= p->end_tok) return true;
    switch (p_type(p)) {
    case TOK_RPAREN: case TOK_RBRACKET: case TOK_RBRACE: case TOK_NEWLINE:
    case TOK_EOF: case TOK_DEDENT: case TOK_INDENT: return true;
    default: return false;
    }
}

static Node *at_node(Parser *p, NodeKind k, const Node *pos) {
    return ast_new(p->arena, k, pos->line, pos->col, pos->span);
}

static Node *unary_node(Parser *p, NodeKind k, const Token *op, int opv, Node *a) {
    Node *n = p_node(p, k, op);
    n->as.bin.op = opv;
    n->as.bin.a = a;
    return n;
}

static Node *binary_node(Parser *p, NodeKind k, const Token *op, int opv, Node *a, Node *b) {
    Node *n = unary_node(p, k, op, opv, a);
    n->as.bin.b = b;
    return n;
}

/* ---- levels 1-6 ---- */

static Node *parse_lambda(Parser *p) {
    const Token *k = p_advance(p);
    Node *fn = p_node(p, N_LAMBDA, k);
    fn->as.func.is_lambda = true;
    fn->as.func.expr_body = true;
    if (!p_check(p, TOK_LPAREN)) {
        p_error(p, p_peek(p), "A kitten needs parentheses around its parameters: kitten(x): x * 2");
        return NULL;
    }
    const Token *open = p_advance(p);
    if (!parse_params(p, &fn->as.func.params) || !p_expect_closer(p, open)) return NULL;
    if (!p_expect(p, TOK_COLON, "':' after the kitten's parameters")) return NULL;
    fn->as.func.body = parse_expr(p);
    return fn->as.func.body ? fn : NULL;
}

static Node *parse_ternary(Parser *p) {
    Node *then = parse_or_expr(p);
    if (!then || !p_check(p, TOK_IF)) return then;
    /* Without `else` this is a trailing modifier (`purr(x) if loud`), which
       belongs to the statement level: rewind and leave the `if` alone. */
    int save = p->pos;
    const Token *iftok = p_advance(p);
    Node *cond = parse_or_expr(p);
    if (!cond) return NULL;
    if (!p_check(p, TOK_ELSE)) {
        p->pos = save;
        return then;
    }
    p_advance(p);
    if (!p_enter(p)) return NULL;
    Node *els = parse_expr(p); /* right-associative: a if b else c if d else e */
    p_leave(p);
    if (!els) return NULL;
    Node *n = p_node(p, N_TERNARY, iftok);
    n->as.cond.cond = cond;
    n->as.cond.then = then;
    n->as.cond.els = els;
    return n;
}

static Node *parse_walrus(Parser *p) {
    if (p_check(p, TOK_NAME) && p_peek_at(p, 1)->type == TOK_COLON_EQUAL) {
        const Token *name = p_advance(p);
        const Token *op = p_advance(p);
        if (!p_enter(p)) return NULL;
        Node *value = parse_walrus(p); /* right-associative */
        p_leave(p);
        if (!value) return NULL;
        Node *target = p_node(p, N_NAME, name);
        target->as.name.name = p_text(p, name);
        return binary_node(p, N_WALRUS, op, 0, target, value);
    }
    Node *n = parse_ternary(p);
    if (n && p_check(p, TOK_COLON_EQUAL)) {
        p_error(p, p_peek(p), "':=' needs a plain name on its left, like (n := len(xs)).");
        return NULL;
    }
    return n;
}

Node *parse_expr(Parser *p) {
    if (!p_check(p, TOK_KITTEN)) return parse_walrus(p);
    if (!p_enter(p)) return NULL; /* a lambda nests its params and body */
    Node *n = parse_lambda(p);
    p_leave(p);
    return n;
}

static Node *parse_not(Parser *p) {
    if (!p_check(p, TOK_NOT)) return parse_bin(p, L_COMPARE);
    const Token *op = p_advance(p);
    if (!p_enter(p)) return NULL;
    Node *a = parse_not(p);
    p_leave(p);
    return a ? unary_node(p, N_NOT, op, TOK_NOT, a) : NULL;
}

static Node *parse_and(Parser *p) {
    ChainMark m = p_chain_begin(p);
    Node *l = parse_not(p);
    while (l && p_check(p, TOK_AND)) {
        const Token *op = p_advance(p);
        Node *r = parse_not(p);
        l = r && p_chain_link(p, op) ? binary_node(p, N_AND, op, TOK_AND, l, r) : NULL;
    }
    p_chain_end(p, m);
    return l;
}

Node *parse_or_expr(Parser *p) {
    ChainMark m = p_chain_begin(p);
    Node *l = parse_and(p);
    while (l && p_check(p, TOK_OR)) {
        const Token *op = p_advance(p);
        Node *r = parse_and(p);
        l = r && p_chain_link(p, op) ? binary_node(p, N_OR, op, TOK_OR, l, r) : NULL;
    }
    p_chain_end(p, m);
    return l;
}

/* ---- levels 7-16: Pratt loop ---- */

static int infix_level(const Parser *p) {
    switch (p_type(p)) {
    case TOK_EQUAL_EQUAL: case TOK_BANG_EQUAL: case TOK_LESS: case TOK_GREATER:
    case TOK_LESS_EQUAL: case TOK_GREATER_EQUAL: case TOK_IN: case TOK_IS:
        return L_COMPARE;
    case TOK_NOT: return p_peek_at(p, 1)->type == TOK_IN ? L_COMPARE : L_NONE;
    case TOK_PIPE_GREATER: return L_PIPE;
    case TOK_QUESTION_QUESTION: return L_COALESCE;
    case TOK_DOTDOT: case TOK_DOTDOT_LESS: return L_RANGE;
    case TOK_PIPE: return L_BITOR;
    case TOK_CARET: return L_BITXOR;
    case TOK_AMP: return L_BITAND;
    case TOK_LESS_LESS: case TOK_GREATER_GREATER: return L_SHIFT;
    case TOK_PLUS: case TOK_MINUS: return L_SUM;
    case TOK_STAR: case TOK_SLASH: case TOK_SLASH_SLASH: case TOK_PERCENT: return L_TERM;
    default: return L_NONE;
    }
}

/* Chained comparison: one N_COMPARE for `a < b <= c`. */
static Node *parse_compare(Parser *p, Node *first) {
    Node *cmp = p_node(p, N_COMPARE, p_peek(p));
    nodelist_push(p->arena, &cmp->as.cmp.operands, first);
    int *ops = NULL, n = 0, cap = 0;
    while (infix_level(p) == L_COMPARE) {
        const Token *t = p_advance(p);
        int op = t->type;
        if (t->type == TOK_NOT) {
            p_advance(p); /* the `in` */
            op = OP_NOT_IN;
        } else if (t->type == TOK_IS && p_match(p, TOK_NOT)) {
            op = OP_IS_NOT;
        }
        Node *r = parse_bin(p, L_PIPE);
        if (!r) return NULL;
        if (n == cap) {
            cap = cap ? cap * 2 : 4;
            int *grown = arena_alloc(p->arena, size_mul((size_t)cap, sizeof(int)));
            if (n) memcpy(grown, ops, (size_t)n * sizeof(int));
            ops = grown;
        }
        ops[n++] = op;
        nodelist_push(p->arena, &cmp->as.cmp.operands, r);
    }
    cmp->as.cmp.ops = ops;
    return cmp;
}

static bool is_placeholder(const Node *n) {
    return n->kind == N_NAME && strcmp(n->as.name.name, "_") == 0;
}

/* x |> rhs. A call on the right gets x as an argument; anything else,
   including a parenthesized call like (make(1)), is called with x. */
static Node *make_pipe(Parser *p, Node *lhs, Node *rhs) {
    if (rhs->kind != N_CALL || rhs == p->last_group) {
        Node *call = at_node(p, N_CALL, rhs);
        call->as.call.callee = rhs;
        nodelist_push(p->arena, &call->as.call.args, lhs);
        return call;
    }
    NodeList *args = &rhs->as.call.args;
    int hole = -1;
    for (int i = 0; i < args->count; i++) {
        const Node *arg = args->items[i];
        if (arg->kind == N_KWARG && is_placeholder(arg->as.kwarg.value)) {
            const Node *u = arg->as.kwarg.value;
            p_error_at(p, u->line, u->col, u->span,
                       "A pipe's '_' must be a whole positional argument, like f(_, a=1).");
            return NULL;
        }
        if (!is_placeholder(arg)) continue;
        if (hole >= 0) {
            const Node *two = args->items[i];
            p_error_at(p, two->line, two->col, two->span, "A pipe can only fill one '_'.");
            return NULL;
        }
        hole = i;
    }
    if (hole >= 0) {
        args->items[hole] = lhs;
    } else {
        nodelist_push(p->arena, args, lhs); /* grow, then shift lhs to the front */
        memmove(args->items + 1, args->items, (size_t)(args->count - 1) * sizeof(Node *));
        args->items[0] = lhs;
    }
    return rhs;
}

static Node *parse_range(Parser *p, Node *start) {
    const Token *op = p_advance(p);
    Node *end = parse_bin(p, L_RANGE + 1);
    if (!end) return NULL;
    Node *step = NULL;
    if (p_is_word(p_peek(p), "by")) {
        p_advance(p);
        step = parse_bin(p, L_RANGE + 1);
        if (!step) return NULL;
    }
    Node *r = p_node(p, N_RANGE, op);
    r->as.range.start = start;
    r->as.range.end = end;
    r->as.range.step = step;
    r->as.range.exclusive = op->type == TOK_DOTDOT_LESS;
    return r;
}

static Node *parse_bin(Parser *p, int min_level) {
    ChainMark m = p_chain_begin(p);
    Node *left = parse_unary(p);
    bool after_range = false;
    while (left) {
        int lvl = infix_level(p);
        if (lvl == L_NONE || lvl < min_level) break;
        const Token *op = p_peek(p);
        if (lvl == L_COMPARE) {
            left = parse_compare(p, left);
            after_range = false;
        } else if (lvl == L_RANGE) {
            if (after_range) {
                p_error(p, op, "Ranges can't be chained; use parentheses.");
                return NULL;
            }
            left = parse_range(p, left);
            after_range = true;
        } else {
            after_range = false;
            p_advance(p);
            Node *rhs;
            if (lvl == L_COALESCE) { /* right-associative */
                if (!p_enter(p)) return NULL;
                rhs = parse_bin(p, L_COALESCE);
                p_leave(p);
            } else {
                rhs = parse_bin(p, lvl + 1);
            }
            if (!rhs) return NULL;
            if (lvl == L_PIPE) left = make_pipe(p, left, rhs);
            else if (lvl == L_COALESCE) left = binary_node(p, N_COALESCE, op, op->type, left, rhs);
            else left = binary_node(p, N_BINARY, op, op->type, left, rhs);
        }
        if (left && !p_chain_link(p, op)) return NULL;
    }
    p_chain_end(p, m);
    return left;
}

/* ---- levels 17-20 ---- */

static Node *parse_postfix(Parser *p);

/* level 19: [ "wait_for" ] postfix */
static Node *parse_await(Parser *p) {
    if (!p_check(p, TOK_WAIT_FOR)) return parse_postfix(p);
    const Token *kw = p_advance(p);
    Node *v = parse_postfix(p);
    if (!v) return NULL;
    Node *n = p_node(p, N_WAIT_FOR, kw);
    n->as.ret.value = v;
    return n;
}

static Node *parse_power(Parser *p) {
    Node *base = parse_await(p);
    if (!base || !p_check(p, TOK_STAR_STAR)) return base;
    const Token *op = p_advance(p);
    if (!p_enter(p)) return NULL;
    Node *exp = parse_unary(p); /* right-associative; allows 2 ** -1 */
    p_leave(p);
    return exp ? binary_node(p, N_BINARY, op, TOK_STAR_STAR, base, exp) : NULL;
}

static Node *parse_unary(Parser *p) {
    TokenType t = p_type(p);
    if (t != TOK_MINUS && t != TOK_PLUS && t != TOK_TILDE) return parse_power(p);
    const Token *op = p_advance(p);
    if (!p_enter(p)) return NULL;
    Node *a = parse_unary(p);
    p_leave(p);
    return a ? unary_node(p, N_UNARY, op, t, a) : NULL;
}

Node *parse_unary_operand(Parser *p) { return parse_unary(p); }

/* `*x` / `**x` items (lists, tuples, sets, dicts, call arguments). */
static Node *parse_star(Parser *p) {
    const Token *op = p_advance(p);
    Node *a = parse_bin(p, L_BITOR);
    if (!a) return NULL;
    return unary_node(p, op->type == TOK_STAR ? N_STARRED : N_DOUBLESTARRED, op, op->type, a);
}

/* A list/tuple/set item: `*x` or an expression. */
static Node *parse_item(Parser *p) {
    return p_check(p, TOK_STAR) ? parse_star(p) : parse_expr(p);
}

static bool parse_comp_fors(Parser *p, NodeList *fors);

/* `bare` is set when the argument is an unparenthesised generator expression. */
static Node *parse_arg(Parser *p, bool *bare) {
    if (p_check(p, TOK_STAR) || p_check(p, TOK_STAR_STAR)) return parse_star(p);
    if (p_check(p, TOK_NAME) && p_peek_at(p, 1)->type == TOK_EQUAL) {
        const Token *name = p_advance(p);
        p_advance(p);
        Node *v = parse_expr(p);
        if (!v) return NULL;
        Node *kw = p_node(p, N_KWARG, name);
        kw->as.kwarg.name = p_text(p, name);
        kw->as.kwarg.value = v;
        return kw;
    }
    Node *e = parse_expr(p);
    if (e && p_check(p, TOK_FOR)) {
        Node *g = at_node(p, N_GENEXP, e);
        g->as.comp.elt = e;
        if (!parse_comp_fors(p, &g->as.comp.fors)) return NULL;
        *bare = true;
        return g;
    }
    return e;
}

static Node *parse_call(Parser *p, Node *callee) {
    const Token *open = p_advance(p);
    Node *call = at_node(p, N_CALL, callee);
    call->as.call.callee = callee;
    while (!at_list_end(p)) {
        bool bare = false;
        Node *arg = parse_arg(p, &bare);
        if (!arg) return NULL;
        if (bare && (call->as.call.args.count > 0 || p_check(p, TOK_COMMA))) {
            p_error_at(p, arg->line, arg->col, arg->span, "%s", GENEXP_PARENS_MSG);
            return NULL;
        }
        nodelist_push(p->arena, &call->as.call.args, arg);
        if (!p_match(p, TOK_COMMA)) break;
    }
    return p_expect_closer(p, open) ? call : NULL;
}

static Node *parse_subscript(Parser *p, Node *obj, bool optional) {
    const Token *open = p_advance(p);
    Node *lo = NULL, *hi = NULL, *step = NULL;
    if (!p_check(p, TOK_COLON) && !(lo = parse_expr(p))) return NULL;
    if (!p_check(p, TOK_COLON)) {
        if (!p_expect_closer(p, open)) return NULL;
        Node *ix = p_node(p, optional ? N_OPT_INDEX : N_INDEX, open);
        ix->as.index.obj = obj;
        ix->as.index.index = lo;
        return ix;
    }
    const Token *colon = p_advance(p);
    if (optional) {
        p_error(p, colon, "'?[' takes a single index, not a slice.");
        return NULL;
    }
    if (!p_check(p, TOK_COLON) && !p_check(p, TOK_RBRACKET) && !(hi = parse_expr(p))) return NULL;
    if (p_match(p, TOK_COLON) && !p_check(p, TOK_RBRACKET) && !(step = parse_expr(p))) return NULL;
    if (!p_expect_closer(p, open)) return NULL;
    Node *sl = p_node(p, N_SLICE, open);
    sl->as.slice.obj = obj;
    sl->as.slice.lo = lo;
    sl->as.slice.hi = hi;
    sl->as.slice.step = step;
    return sl;
}

static Node *parse_postfix(Parser *p) {
    ChainMark m = p_chain_begin(p);
    Node *n = parse_atom(p);
    while (n) {
        const Token *t = p_peek(p);
        switch (t->type) {
        case TOK_LPAREN:
        case TOK_LBRACKET:
        case TOK_QUESTION_BRACKET:
        case TOK_DOT:
        case TOK_QUESTION_DOT:
            if (!p_chain_link(p, t)) return NULL;
            break;
        default:
            p_chain_end(p, m);
            return n;
        }
        switch (t->type) {
        case TOK_LPAREN:
        case TOK_LBRACKET:
        case TOK_QUESTION_BRACKET:
            if (!p_enter(p)) return NULL; /* arguments and indexes nest */
            n = t->type == TOK_LPAREN ? parse_call(p, n)
                                      : parse_subscript(p, n, t->type == TOK_QUESTION_BRACKET);
            p_leave(p);
            break;
        case TOK_DOT:
        case TOK_QUESTION_DOT: {
            p_advance(p);
            const Token *name = p_peek(p);
            if (name->type != TOK_NAME && !(name->type >= TOK_CAT && name->type <= TOK_VOID)) {
                p_error_expected(p, t->type == TOK_DOT ? "an attribute name after '.'"
                                                       : "an attribute name after '?.'");
                return NULL;
            }
            p_advance(p);
            Node *a = p_node(p, t->type == TOK_DOT ? N_ATTR : N_OPT_ATTR, name);
            a->as.attr.obj = n;
            a->as.attr.attr = p_text(p, name);
            n = a;
            break;
        }
        default: NYA_ASSERT(0);
        }
    }
    return NULL;
}

/* ---- atoms: literals, names, displays, comprehensions ---- */

static bool parse_comp_fors(Parser *p, NodeList *fors) {
    while (p_check(p, TOK_FOR)) {
        Node *cf = p_node(p, N_COMP_FOR, p_advance(p));
        if (!parse_targets(p, &cf->as.compfor.targets)) return false;
        if (!p_expect(p, TOK_IN, "'in' after the loop target")) return false;
        if (!(cf->as.compfor.iter = parse_or_expr(p))) return false;
        while (p_match(p, TOK_IF)) {
            Node *c = parse_or_expr(p);
            if (!c) return false;
            nodelist_push(p->arena, &cf->as.compfor.conds, c);
        }
        nodelist_push(p->arena, fors, cf);
    }
    return true;
}

static Node *finish_comp(Parser *p, Node *comp, const Token *open) {
    if (!parse_comp_fors(p, &comp->as.comp.fors)) return NULL;
    return p_expect_closer(p, open) ? comp : NULL;
}

/* Remaining `, item` entries of a list/tuple/set display, then the closer. */
static Node *finish_items(Parser *p, Node *coll, const Token *open) {
    while (p_match(p, TOK_COMMA)) {
        if (at_list_end(p)) break;
        Node *it = parse_item(p);
        if (!it) return NULL;
        nodelist_push(p->arena, &coll->as.list.items, it);
    }
    return p_expect_closer(p, open) ? coll : NULL;
}

static Node *parse_paren(Parser *p) {
    const Token *open = p_advance(p);
    if (p_match(p, TOK_RPAREN)) return p_node(p, N_TUPLE, open);
    Node *first = parse_item(p);
    if (!first) return NULL;
    if (first->kind != N_STARRED && p_check(p, TOK_FOR)) {
        Node *g = p_node(p, N_GENEXP, open);
        g->as.comp.elt = first;
        return finish_comp(p, g, open);
    }
    if (!p_check(p, TOK_COMMA)) {
        if (first->kind == N_STARRED) {
            p_error_at(p, first->line, first->col, first->span,
                       "A starred item needs a tuple here; add a comma: (*x,)");
            return NULL;
        }
        if (!p_expect_closer(p, open)) return NULL;
        p->last_group = first; /* grouping: `x |> (f(a))` calls the result */
        return first;
    }
    Node *tup = p_node(p, N_TUPLE, open);
    nodelist_push(p->arena, &tup->as.list.items, first);
    return finish_items(p, tup, open);
}

static Node *parse_list(Parser *p) {
    const Token *open = p_advance(p);
    Node *list = p_node(p, N_LIST, open);
    if (p_match(p, TOK_RBRACKET)) return list;
    Node *first = parse_item(p);
    if (!first) return NULL;
    if (first->kind != N_STARRED && p_check(p, TOK_FOR)) {
        Node *comp = p_node(p, N_LISTCOMP, open);
        comp->as.comp.elt = first;
        return finish_comp(p, comp, open);
    }
    nodelist_push(p->arena, &list->as.list.items, first);
    return finish_items(p, list, open);
}

/* One `key: value` or `**mapping` entry of a dict display. */
static bool parse_dict_entry(Parser *p, Node *dict) {
    Node *k, *v = NULL;
    if (p_check(p, TOK_STAR_STAR)) {
        if (!(k = parse_star(p))) return false;
    } else {
        if (!(k = parse_expr(p))) return false;
        if (!p_expect(p, TOK_COLON, "':' after the dict key")) return false;
        if (!(v = parse_expr(p))) return false;
    }
    nodelist_push(p->arena, &dict->as.list.items, k);
    nodelist_push(p->arena, &dict->as.list.items, v);
    return true;
}

static Node *finish_dict(Parser *p, Node *dict, const Token *open) {
    while (p_match(p, TOK_COMMA)) {
        if (at_list_end(p)) break;
        if (!parse_dict_entry(p, dict)) return NULL;
    }
    return p_expect_closer(p, open) ? dict : NULL;
}

static Node *parse_brace(Parser *p) {
    const Token *open = p_advance(p);
    if (p_match(p, TOK_RBRACE)) return p_node(p, N_DICT, open); /* {} is a dict */
    if (p_check(p, TOK_STAR_STAR)) {
        Node *dict = p_node(p, N_DICT, open);
        return parse_dict_entry(p, dict) ? finish_dict(p, dict, open) : NULL;
    }
    Node *first = parse_item(p);
    if (!first) return NULL;
    bool plain = first->kind != N_STARRED;
    if (plain && p_match(p, TOK_COLON)) {
        Node *val = parse_expr(p);
        if (!val) return NULL;
        if (p_check(p, TOK_FOR)) {
            Node *comp = p_node(p, N_DICTCOMP, open);
            comp->as.comp.elt = first;
            comp->as.comp.val = val;
            return finish_comp(p, comp, open);
        }
        Node *dict = p_node(p, N_DICT, open);
        nodelist_push(p->arena, &dict->as.list.items, first);
        nodelist_push(p->arena, &dict->as.list.items, val);
        return finish_dict(p, dict, open);
    }
    if (plain && p_check(p, TOK_FOR)) {
        Node *comp = p_node(p, N_SETCOMP, open);
        comp->as.comp.elt = first;
        return finish_comp(p, comp, open);
    }
    Node *set = p_node(p, N_SET, open);
    nodelist_push(p->arena, &set->as.list.items, first);
    return finish_items(p, set, open);
}

/* Bracket displays nest: every path back into the expression parser from
   inside one (items, `*x`, `**x`, comprehension clauses) goes through here. */
static Node *parse_bracketed(Parser *p, Node *(*fn)(Parser *)) {
    if (!p_enter(p)) return NULL;
    Node *n = fn(p);
    p_leave(p);
    return n;
}

static Node *parse_atom(Parser *p) {
    const Token *t = p_peek(p);
    Node *n;
    switch (t->type) {
    case TOK_NAME:
        if (p_is_word(t, "lambda") && p_peek_at(p, 1)->type == TOK_NAME) {
            p_error(p, t, "Nyathon uses 'kitten' instead of 'lambda': kitten(x): x * 2");
            return NULL;
        }
        p_advance(p);
        n = p_node(p, N_NAME, t);
        n->as.name.name = p_text(p, t);
        return n;
    case TOK_INT:
        p_advance(p);
        n = p_node(p, N_INT, t);
        n->as.ival = t->int_value;
        return n;
    case TOK_FLOAT:
        p_advance(p);
        n = p_node(p, N_FLOAT, t);
        n->as.fval = t->float_value;
        return n;
    case TOK_STRING: {
        int index = p->pos;
        p_advance(p);
        return parse_string(p, t, index);
    }
    case TOK_AWAKE:
    case TOK_ASLEEP:
        p_advance(p);
        n = p_node(p, N_BOOL, t);
        n->as.bval = t->type == TOK_AWAKE;
        return n;
    case TOK_VOID: p_advance(p); return p_node(p, N_VOID, t);
    case TOK_MYSELF: p_advance(p); return p_node(p, N_MYSELF, t);
    case TOK_CAT:
        p_error(p, t, "%s", CAT_NAME_MSG);
        return NULL;
    case TOK_ELDER: {
        const Token *dot = p_peek_at(p, 1);
        const Token *nm = p_peek_at(p, 2);
        if (dot->type != TOK_DOT ||
            (nm->type != TOK_NAME && !(nm->type >= TOK_CAT && nm->type <= TOK_VOID))) {
            p_error(p, t, "'elder' must be followed by a method name, like elder.born(name).");
            return NULL;
        }
        p_advance(p);
        p_advance(p);
        p_advance(p);
        n = p_node(p, N_ELDER, t);
        n->as.name.name = p_text(p, nm);
        n->as.name.depth = n->as.name.slot = -1;
        return n;
    }
    case TOK_LPAREN: return parse_bracketed(p, parse_paren);
    case TOK_LBRACKET: return parse_bracketed(p, parse_list);
    case TOK_LBRACE: return parse_bracketed(p, parse_brace);
    case TOK_KITTEN:
        p_error(p, t, "A kitten inside a bigger expression needs parentheses: (kitten(x): x * 2)");
        return NULL;
    default:
        p_error_expected(p, "an expression");
        return NULL;
    }
}

/* ---- string templates ---- */

static bool is_ident_char(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c >= 0x80;
}

/* Bytes taken by the (already validated) escape whose backslash is at s. */
static int escape_len(const char *s, const char *end) {
    if (s + 1 >= end) return 1;
    if (s[1] == 'x') return 4;
    if (s[1] == 'u') {
        const char *q = s + 2;
        while (q < end && *q != '}') q++;
        return (int)(q - s) + (q < end ? 1 : 0);
    }
    return 2;
}

static const char *interp_end(const char *s, const char *end, const char *floor);

/* s is at the opening quote of a string nested inside an interpolation.
   Returns the byte after its closing quote(s), or NULL. Mirrors the lexer's
   scan_string_body (the lexer has already validated the text). */
static const char *skip_quoted(const char *s, const char *end, const char *floor) {
    char q = *s;
    bool tri = s + 2 < end && s[1] == q && s[2] == q;
    bool raw = s > floor && s[-1] == 'r' &&
               (s - 1 == floor || !is_ident_char((unsigned char)s[-2]));
    s += tri ? 3 : 1;
    while (s < end) {
        char c = *s;
        if (c == q && (!tri || (s + 2 < end && s[1] == q && s[2] == q))) return s + (tri ? 3 : 1);
        if (c == '\\') s += raw ? 2 : escape_len(s, end);
        else if (!raw && c == '{' && s + 1 < end && s[1] == '{') s += 2;
        else if (!raw && c == '{') {
            const char *e = interp_end(s + 1, end, floor);
            if (!e) return NULL;
            s = e + 1;
        } else if (!raw && c == '}' && s + 1 < end && s[1] == '}') s += 2;
        else s++;
    }
    return NULL;
}

/* s is just past the '{' of an interpolation. Returns its matching '}' (same
   bracket and nested-string rules as the lexer's scan_interp), or NULL. */
static const char *interp_end(const char *s, const char *end, const char *floor) {
    char stack[64];
    int sp = 0;
    stack[sp++] = '}';
    while (s < end) {
        char c = *s;
        if (c == '"' || c == '\'') {
            if (!(s = skip_quoted(s, end, floor))) return NULL;
        } else if (c == '{' || c == '(' || c == '[') {
            if (sp == (int)sizeof stack) return NULL;
            stack[sp++] = c == '{' ? '}' : c == '(' ? ')' : ']';
            s++;
        } else if (c == '}' || c == ')' || c == ']') {
            if (stack[sp - 1] == c && --sp == 0) return s;
            s++;
        } else s++;
    }
    return NULL;
}

/* First ':' outside brackets and nested strings in [s, close): the format spec. */
static const char *find_spec_colon(const char *s, const char *close, const char *end,
                                   const char *floor) {
    int depth = 0;
    while (s < close) {
        char c = *s;
        if (c == '"' || c == '\'') {
            if (!(s = skip_quoted(s, end, floor))) return NULL;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') depth++;
        else if ((c == ')' || c == ']' || c == '}') && depth > 0) depth--;
        else if (c == ':' && depth == 0) return s;
        s++;
    }
    return NULL;
}

/* Source position while walking a string token's bytes. */
typedef struct { const char *at; int line, col; } Cursor;

static void cursor_to(Cursor *c, const char *target) {
    for (; c->at < target; c->at++) {
        if (*c->at == '\n') { c->line++; c->col = 1; }
        else if (((unsigned char)*c->at & 0xC0) != 0x80) c->col++;
    }
}

static Node *string_node(Parser *p, const Token *at, const Cursor *pos, const char *s,
                         int len, bool raw) {
    Buf b;
    buf_init(&b);
    int bad = 0;
    if (!decode_string_segment(s, len, raw, &b, &bad)) {
        buf_free(&b);
        p_error(p, at, "Bad escape in string.");
        return NULL;
    }
    Node *n = ast_new(p->arena, N_STRING, pos->line, pos->col, 1);
    n->as.str.s = arena_strdup(p->arena, b.data ? b.data : "", b.len);
    n->as.str.len = (int)b.len;
    buf_free(&b);
    return n;
}

static bool add_literal(Parser *p, Node *tm, const Token *t, const Cursor *pos,
                        const char *to, bool raw) {
    if (to <= pos->at) return true;
    Node *s = string_node(p, t, pos, pos->at, (int)(to - pos->at), raw);
    if (!s) return false;
    nodelist_push(p->arena, &tm->as.tmpl.parts, s);
    return true;
}

/* Marks the outer parser failed for an error recorded inside a template's
   `{...}`, adding the literal-brace hint. */
static void fail_in_template(Parser *p, int tok_index) {
    if (!p->err->hint[0]) diag_hint(p->err, "%s", BRACE_HINT);
    p->failed = true;
    p->err_pos = tok_index;
}

/* Parses the expression text [s, e) of one interpolation. `start` is the
   source position of s; `stop` the position of e, whose character (`}`,
   `:` or `=`) is `stop_char`. The text is lexed as "(" text "\n)" so that
   newlines inside it are ignored and a comment can't swallow the closer;
   token and error positions are mapped back into the string. */
static Node *parse_interp_expr(Parser *p, int tok_index, const char *s, const char *e,
                               Cursor start, Cursor stop, char stop_char) {
    size_t n = (size_t)(e - s);
    char *buf = malloc(size_add(n, 3));
    if (!buf) buf_oom();
    buf[0] = '(';
    memcpy(buf + 1, s, n);
    buf[n + 1] = '\n';
    buf[n + 2] = ')';
    int last_line = 2; /* line of the synthetic ')' */
    for (size_t i = 0; i < n; i++)
        if (s[i] == '\n') last_line++;

    TokenList toks;
    Node *result = NULL;
    if (!lex_source(buf, n + 3, p->file, &toks, p->err)) {
        Diag *d = p->err;
        if (d->line == last_line) { d->line = stop.line; d->col = stop.col; }
        else if (d->line == 1) { d->line = start.line; d->col = start.col + d->col - 2; }
        else d->line = start.line + d->line - 1;
        fail_in_template(p, tok_index);
        free(buf);
        return NULL;
    }
    int end_tok = toks.count - 1;
    while (end_tok > 0 && toks.items[end_tok].type != TOK_RPAREN) end_tok--;
    NYA_ASSERT(end_tok > 0 && toks.items[0].type == TOK_LPAREN);
    for (int i = 0; i < toks.count; i++) {
        Token *k = &toks.items[i];
        if (i >= end_tok) { k->line = stop.line; k->col = stop.col; }
        else if (k->line == 1) { k->line = start.line; k->col = start.col + k->col - 2; }
        else k->line = start.line + k->line - 1;
    }

    Parser sub;
    memset(&sub, 0, sizeof sub);
    sub.toks = toks.items;
    sub.count = toks.count;
    sub.pos = 1;
    sub.file = p->file;
    sub.arena = p->arena;
    sub.err = p->err;
    sub.nest = p->nest;
    sub.end_tok = end_tok;
    sub.end_char = stop_char;
    Node *x = NULL;
    if (p_enter(&sub)) { /* the interpolation is one nesting level */
        x = parse_expr(&sub);
        p_leave(&sub);
    }
    if (sub.hw > p->hw) p->hw = sub.hw;
    if (x && sub.pos != end_tok) {
        char d[64];
        p_error(&sub, p_peek(&sub), "Expected the end of the '{...}' expression, found %s.",
                p_describe(&sub, p_peek(&sub), d, sizeof d));
    }
    if (sub.failed) fail_in_template(p, tok_index);
    else result = x;
    tokens_free(&toks);
    free(buf);
    return result;
}

/* One `{expr}`, `{expr:spec}` or `{expr=}`; c is just past the '{' and is
   left at the matching '}' (close). */
static bool parse_interp(Parser *p, Node *tm, const Token *t, int tok_index, Cursor *c,
                         const char *close, const Cursor *brace) {
    const char *end = t->start + t->length;
    const char *s = c->at;
    const char *colon = find_spec_colon(s, close, end, t->start);
    const char *expr_end = colon ? colon : close;

    /* Debug form: the text ends in '=' (not part of ==, !=, <=, >=). */
    const char *e = expr_end;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
    bool debug = e > s && e[-1] == '=' &&
                 !(e - 1 > s && (e[-2] == '=' || e[-2] == '!' || e[-2] == '<' || e[-2] == '>'));
    const char *x_end = debug ? e - 1 : expr_end;

    Cursor start = *c, stop = *c;
    cursor_to(&stop, x_end);
    Node *x = parse_interp_expr(p, tok_index, s, x_end, start, stop, *x_end);
    if (!x) return false;
    if (debug && !add_literal(p, tm, t, &start, expr_end, true)) return false;

    Node *spec = NULL;
    if (colon) {
        Cursor sc = *c;
        cursor_to(&sc, colon + 1);
        for (const char *q = colon + 1; q < close; q++) {
            if (*q == '{' || *q == '}') {
                Cursor bc = sc;
                cursor_to(&bc, q);
                p_error_at(p, bc.line, bc.col, 1,
                           "A format spec can't contain '{' or '}' in this version of Nyathon.");
                fail_in_template(p, tok_index);
                return false;
            }
        }
        int spec_len = (int)(close - colon - 1);
        if (spec_len > 0 && !(spec = string_node(p, t, &sc, colon + 1, spec_len, false))) return false;
    }
    Node *part = ast_new(p->arena, N_BINARY, brace->line, brace->col, 1);
    part->as.bin.op = debug ? OP_FORMAT_DEBUG : OP_FORMAT;
    part->as.bin.a = x;
    part->as.bin.b = spec;
    nodelist_push(p->arena, &tm->as.tmpl.parts, part);
    cursor_to(c, close);
    return true;
}

static Node *parse_string(Parser *p, const Token *t, int tok_index) {
    bool raw = (t->flags & STR_RAW) != 0;
    int quotes = (t->flags & STR_TRIPLE) ? 3 : 1;
    int prefix = raw ? 1 : 0;
    const char *body = t->start + prefix + quotes;
    const char *end = t->start + t->length - quotes;
    NYA_ASSERT(end >= body);
    Cursor c = { t->start, t->line, t->col };
    cursor_to(&c, body);
    if (!(t->flags & STR_HAS_INTERP)) {
        Node *s = string_node(p, t, &c, body, (int)(end - body), raw);
        if (s) s->span = p_span(t);
        return s;
    }

    Node *tm = p_node(p, N_TEMPLATE, t);
    Cursor seg = c; /* start of the pending literal text */
    while (c.at < end) {
        char ch = *c.at;
        if (ch == '\\') {
            cursor_to(&c, c.at + escape_len(c.at, end));
        } else if ((ch == '{' || ch == '}') && c.at + 1 < end && c.at[1] == ch) {
            cursor_to(&c, c.at + 2);
        } else if (ch == '{') {
            if (!add_literal(p, tm, t, &seg, c.at, false)) return NULL;
            Cursor brace = c;
            cursor_to(&c, c.at + 1);
            const char *close = interp_end(c.at, t->start + t->length, t->start);
            if (!close || close >= end) {
                p_error(p, t, "Nyathon internal error: unbalanced interpolation.");
                return NULL;
            }
            if (!parse_interp(p, tm, t, tok_index, &c, close, &brace)) return NULL;
            cursor_to(&c, close + 1);
            seg = c;
        } else {
            cursor_to(&c, c.at + 1);
        }
    }
    return add_literal(p, tm, t, &seg, end, false) ? tm : NULL;
}

/* ---- types ---- */

static Node *parse_type_atom(Parser *p) {
    const Token *tok = p_peek(p);
    Node *t;
    if (tok->type == TOK_VOID) {
        p_advance(p);
        t = p_node(p, N_VOID, tok);
    } else if (tok->type == TOK_NAME) {
        p_advance(p);
        t = p_node(p, N_NAME, tok);
        t->as.name.name = p_text(p, tok);
        while (p_check(p, TOK_DOT)) {
            p_advance(p);
            const Token *name = p_peek(p);
            if (!p_expect(p, TOK_NAME, "a type name after '.'")) return NULL;
            Node *a = p_node(p, N_ATTR, name);
            a->as.attr.obj = t;
            a->as.attr.attr = p_text(p, name);
            t = a;
        }
        if (p_check(p, TOK_LBRACKET)) {
            const Token *open = p_advance(p);
            Node *arg = parse_type(p);
            if (!arg) return NULL;
            if (p_check(p, TOK_COMMA)) {
                Node *tup = p_node(p, N_TUPLE, open);
                nodelist_push(p->arena, &tup->as.list.items, arg);
                while (p_match(p, TOK_COMMA) && !p_check(p, TOK_RBRACKET)) {
                    Node *more = parse_type(p);
                    if (!more) return NULL;
                    nodelist_push(p->arena, &tup->as.list.items, more);
                }
                arg = tup;
            }
            if (!p_expect_closer(p, open)) return NULL;
            Node *ix = p_node(p, N_INDEX, open);
            ix->as.index.obj = t;
            ix->as.index.index = arg;
            t = ix;
        }
    } else {
        p_error_expected(p, "a type");
        return NULL;
    }
    if (p_check(p, TOK_QUESTION)) t = unary_node(p, N_UNARY, p_advance(p), OP_OPTIONAL, t);
    return t;
}

Node *parse_type(Parser *p) {
    if (!p_enter(p)) return NULL;
    ChainMark m = p_chain_begin(p);
    Node *t = parse_type_atom(p);
    while (t && p_check(p, TOK_PIPE)) {
        const Token *op = p_advance(p);
        Node *r = parse_type_atom(p);
        t = r && p_chain_link(p, op) ? binary_node(p, N_BINARY, op, TOK_PIPE, t, r) : NULL;
    }
    p_chain_end(p, m);
    p_leave(p);
    return t;
}

/* ---- parameters ---- */

bool parse_params(Parser *p, NodeList *out) {
    bool seen_default = false, seen_star = false;
    const char *kw_name = NULL;
    int first = out->count;
    while (!at_list_end(p)) {
        const Token *t = p_peek(p);
        if (kw_name) {
            p_error(p, t, "'**%s' must be the last parameter.", kw_name);
            return false;
        }
        Node *prm;
        if (t->type == TOK_STAR) {
            p_advance(p);
            if (seen_star) {
                p_error(p, t, "Only one '*' or '*args' parameter is allowed.");
                return false;
            }
            seen_star = true;
            if (p_check(p, TOK_NAME)) {
                const Token *name = p_advance(p);
                prm = p_node(p, N_PARAM, name);
                prm->as.param.name = p_text(p, name);
                prm->as.param.kind = 1;
            } else {
                prm = p_node(p, N_PARAM, t);
                prm->as.param.kind = 3;
            }
        } else if (t->type == TOK_STAR_STAR) {
            p_advance(p);
            const Token *name = p_peek(p);
            if (!p_expect(p, TOK_NAME, "a parameter name after '**'")) return false;
            prm = p_node(p, N_PARAM, name);
            prm->as.param.name = kw_name = p_text(p, name);
            prm->as.param.kind = 2;
        } else if (t->type == TOK_NAME) {
            p_advance(p);
            prm = p_node(p, N_PARAM, t);
            prm->as.param.name = p_text(p, t);
            if (p_match(p, TOK_COLON) && !(prm->as.param.type = parse_type(p))) return false;
            if (p_match(p, TOK_EQUAL)) {
                if (!(prm->as.param.def = parse_expr(p))) return false;
                seen_default = true;
            } else if (seen_default && !seen_star) {
                p_error(p, t, "Parameter '%s' needs a default value because an earlier parameter has one.",
                        prm->as.param.name);
                return false;
            }
        } else if (t->type == TOK_MYSELF) {
            bool first_error = !p->failed;
            p_error(p, t, "'myself' can't be a parameter.");
            if (first_error)
                diag_hint(p->err, "'myself' is always available in methods — remove it from the parameter list.");
            return false;
        } else if (t->type == TOK_CAT) {
            p_error(p, t, "%s", CAT_NAME_MSG);
            return false;
        } else {
            p_error_expected(p, "a parameter name");
            return false;
        }
        if (prm->as.param.name) {
            for (int i = first; i < out->count; i++) {
                const char *other = out->items[i]->as.param.name;
                if (other && strcmp(other, prm->as.param.name) == 0) {
                    p_error_at(p, prm->line, prm->col, prm->span, "Parameter '%s' appears twice.",
                               prm->as.param.name);
                    return false;
                }
            }
        }
        nodelist_push(p->arena, out, prm);
        if (!p_match(p, TOK_COMMA)) break;
    }
    for (int i = first; i < out->count; i++) {
        const Node *bare = out->items[i];
        if (bare->as.param.kind != 3) continue;
        bool named_after = false;
        for (int j = i + 1; j < out->count; j++)
            if (out->items[j]->as.param.kind == 0) named_after = true;
        if (!named_after) {
            p_error_at(p, bare->line, bare->col, bare->span,
                       "A bare '*' must be followed by at least one named parameter.");
            return false;
        }
    }
    return true;
}

/* ---- expression lists ---- */

bool parse_expr_list(Parser *p, NodeList *out, bool *trailing_comma) {
    *trailing_comma = false;
    for (;;) {
        Node *it = parse_item(p);
        if (!it) return false;
        nodelist_push(p->arena, out, it);
        if (!p_match(p, TOK_COMMA)) return true;
        if (at_list_end(p) || p_check(p, TOK_SEMICOLON) || p_check(p, TOK_EQUAL)) {
            *trailing_comma = true;
            return true;
        }
    }
}

/* ---- assignment targets ---- */

bool check_targets(Parser *p, NodeList *items) {
    bool starred = false;
    for (int i = 0; i < items->count; i++) {
        Node *it = items->items[i];
        if (it->kind == N_STARRED) {
            if (starred) {
                p_error_at(p, it->line, it->col, it->span, "Only one '*' target is allowed here.");
                return false;
            }
            starred = true;
        }
        if (!(items->items[i] = check_target(p, it))) return false;
    }
    return true;
}

Node *check_target(Parser *p, Node *n) {
    switch (n->kind) {
    case N_NAME: case N_ATTR: case N_INDEX: case N_SLICE:
        return n;
    case N_STARRED:
        if (n->as.bin.a->kind == N_NAME) return n;
        p_error_at(p, n->line, n->col, n->span, "Only a name can be starred in a target, like *rest.");
        return NULL;
    case N_TUPLE: case N_LIST:
        return check_targets(p, &n->as.list.items) ? n : NULL;
    case N_SET: /* {name, age} = pet: dict destructuring by key */
        for (int i = 0; i < n->as.list.items.count; i++) {
            const Node *it = n->as.list.items.items[i];
            if (it->kind != N_NAME) {
                p_error_at(p, it->line, it->col, it->span,
                           "Dict destructuring takes plain names, like {name, age}.");
                return NULL;
            }
        }
        n->kind = N_DICT_PATTERN_TARGET;
        return n;
    case N_OPT_ATTR: case N_OPT_INDEX:
        p_error_at(p, n->line, n->col, n->span, "Can't assign to an optional chain ('?.' or '?[').");
        return NULL;
    default:
        p_error_at(p, n->line, n->col, n->span, "Can't assign to this expression.");
        return NULL;
    }
}

bool parse_targets(Parser *p, NodeList *out) {
    int first = out->count;
    do {
        Node *t = p_check(p, TOK_STAR) ? parse_star(p) : parse_bin(p, L_PIPE);
        if (!t) return false;
        nodelist_push(p->arena, out, t);
    } while (p_match(p, TOK_COMMA) && !p_check(p, TOK_IN));
    NodeList mine = { out->items + first, out->count - first, out->count - first };
    return check_targets(p, &mine);
}

/* Help-note text of a string token: literal pieces decoded as usual, but each
   `{...}` interpolation is kept as its exact source text, braces included.
   Result is an arena string, not yet cleaned (see doc_clean). NULL on a bad
   escape (the token was already parsed once, so this does not happen). */
const char *string_doc_text(Parser *p, const Token *t) {
    bool raw = (t->flags & STR_RAW) != 0;
    int quotes = (t->flags & STR_TRIPLE) ? 3 : 1;
    const char *body = t->start + (raw ? 1 : 0) + quotes;
    const char *end = t->start + t->length - quotes;
    NYA_ASSERT(end >= body);
    bool interp = (t->flags & STR_HAS_INTERP) != 0;
    Buf b;
    buf_init(&b);
    const char *seg = body, *c = body;
    bool ok = true;
    int bad = 0;
    while (ok && c < end) {
        if (!interp) { c = end; break; }
        if (*c == '\\') {
            c += escape_len(c, end);
        } else if ((*c == '{' || *c == '}') && c + 1 < end && c[1] == *c) {
            c += 2;
        } else if (*c == '{') {
            const char *close = interp_end(c + 1, t->start + t->length, t->start);
            if (!close || close >= end) { ok = false; break; }
            ok = decode_string_segment(seg, (int)(c - seg), raw, &b, &bad);
            if (ok) buf_append(&b, c, (size_t)(close + 1 - c));
            c = close + 1;
            seg = c;
        } else {
            c++;
        }
    }
    if (ok) ok = decode_string_segment(seg, (int)(end - seg), raw, &b, &bad);
    const char *r = ok ? arena_strdup(p->arena, b.data ? b.data : "", b.len) : NULL;
    buf_free(&b);
    return r;
}
