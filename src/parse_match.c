/* `match` statements and expressions, and the patterns inside their `case` lines
 * Private to the parser: see parser_internal.h.
 *
 * Patterns are parsed directly from tokens, not as expressions: a bare NAME is a
 * capture, a dotted name is a value, and `Name(...)` takes patterns as arguments.
 * Literals reuse the expression parser one unary operand at a time. */
#include <string.h>

#include "parser_internal.h"

static const char *const NOT_A_PATTERN =
    "This can't be a case pattern. Patterns are literals, names, _, ranges, [lists], "
    "{dicts} and Clan(...) forms.";

static bool attr_name_ok(const Token *t) {
    return t->type == TOK_NAME || (t->type >= TOK_CAT && t->type <= TOK_VOID);
}

static bool at_range_op(const Parser *p) {
    return p_check(p, TOK_DOTDOT) || p_check(p, TOK_DOTDOT_LESS);
}

static Node *range_name_error(Parser *p, const Node *at) {
    p_error_at(p, at->line, at->col, at->span,
               "Range pattern bounds must be literals or dotted names like Limits.LOW.");
    return NULL;
}

static Node *not_a_pattern_at(Parser *p, const Node *at) {
    p_error_at(p, at->line, at->col, at->span, "%s", NOT_A_PATTERN);
    return NULL;
}

/* ---- values: dotted names and literals ---- */

/* NAME { "." NAME } as N_NAME / N_ATTR nodes; *dots = number of dots. */
static Node *dotted_name(Parser *p, int *dots) {
    const Token *t = p_advance(p);
    Node *n = p_node(p, N_NAME, t);
    n->as.name.name = p_text(p, t);
    n->as.name.depth = n->as.name.slot = -1;
    *dots = 0;
    while (p_check(p, TOK_DOT)) {
        p_advance(p);
        const Token *nm = p_peek(p);
        if (!attr_name_ok(nm)) {
            p_error_expected(p, "an attribute name after '.'");
            return NULL;
        }
        p_advance(p);
        Node *a = p_node(p, N_ATTR, nm);
        a->as.attr.obj = n;
        a->as.attr.attr = p_text(p, nm);
        n = a;
        (*dots)++;
    }
    return n;
}

static bool is_number(const Node *n) {
    if (n->kind == N_INT || n->kind == N_FLOAT) return true;
    return n->kind == N_UNARY && (n->as.bin.op == TOK_MINUS || n->as.bin.op == TOK_PLUS) &&
           (n->as.bin.a->kind == N_INT || n->as.bin.a->kind == N_FLOAT);
}

/* A literal: int, float, plain string, awake, asleep, void, or a signed number. */
static Node *literal_value(Parser *p) {
    Node *n = parse_unary_operand(p);
    if (!n) return NULL;
    if (n->kind == N_TEMPLATE) {
        p_error_at(p, n->line, n->col, n->span, "A case pattern can't be a template string.");
        return NULL;
    }
    if (is_number(n) || n->kind == N_STRING || n->kind == N_BOOL || n->kind == N_VOID) return n;
    return not_a_pattern_at(p, n);
}

/* A range bound: a number or a dotted name. */
static Node *range_bound(Parser *p) {
    if (p_check(p, TOK_NAME)) {
        int dots;
        Node *n = dotted_name(p, &dots);
        return n && dots == 0 ? range_name_error(p, n) : n;
    }
    TokenType t = p_type(p);
    if (t != TOK_INT && t != TOK_FLOAT && t != TOK_MINUS && t != TOK_PLUS) {
        p_error_expected(p, "a number or a dotted name as the range bound");
        return NULL;
    }
    Node *n = literal_value(p);
    if (n && !is_number(n)) return not_a_pattern_at(p, n);
    return n;
}

/* start (already parsed) `..`/`..<` end [`by` step]  ->  PatRange. */
static Node *finish_range(Parser *p, Node *start, const Token *first) {
    const Token *op = p_advance(p);
    Node *end = range_bound(p);
    if (!end) return NULL;
    Node *step = NULL;
    if (p_is_word(p_peek(p), "by")) {
        p_advance(p);
        if (!(step = range_bound(p))) return NULL;
    }
    Node *r = p_node(p, N_RANGE, op);
    r->as.range.start = start;
    r->as.range.end = end;
    r->as.range.step = step;
    r->as.range.exclusive = op->type == TOK_DOTDOT_LESS;
    Node *pr = p_node(p, N_PAT_RANGE, first);
    pr->as.ret.value = r;
    return pr;
}

/* ---- patterns ---- */

static Node *parse_star_item(Parser *p) {
    const Token *star = p_advance(p);
    const Token *nm = p_peek(p);
    if (nm->type != TOK_NAME) {
        p_error_expected(p, "a name after '*'");
        return NULL;
    }
    p_advance(p);
    Node *s = p_node(p, N_PAT_STAR, star);
    s->as.name.depth = s->as.name.slot = -1;
    s->as.name.name = p_is_word(nm, "_") ? NULL : p_text(p, nm);
    return s;
}

/* Items of a sequence pattern up to (not including) the closer; `first` may be
   an already parsed first item. */
static bool parse_seq_items(Parser *p, Node *seq, TokenType closer, Node *first) {
    int stars = first && first->kind == N_PAT_STAR ? 1 : 0;
    if (first) nodelist_push(p->arena, &seq->as.list.items, first);
    for (;;) {
        if (first) {
            first = NULL;
            if (!p_match(p, TOK_COMMA)) break;
        }
        if (p_check(p, closer)) break;
        Node *item;
        if (p_check(p, TOK_STAR)) {
            const Token *star = p_peek(p);
            if (++stars > 1) {
                p_error(p, star, "A list pattern can have only one '*' part.");
                return false;
            }
            item = parse_star_item(p);
        } else {
            item = parse_pattern(p);
        }
        if (!item) return false;
        nodelist_push(p->arena, &seq->as.list.items, item);
        if (!p_match(p, TOK_COMMA)) break;
    }
    return true;
}

static Node *parse_list_pattern(Parser *p) {
    const Token *open = p_advance(p);
    Node *seq = p_node(p, N_PAT_SEQ, open);
    if (!parse_seq_items(p, seq, TOK_RBRACKET, NULL) || !p_expect_closer(p, open)) return NULL;
    return seq;
}

static Node *parse_paren_pattern(Parser *p) {
    const Token *open = p_advance(p);
    Node *seq = p_node(p, N_PAT_SEQ, open);
    if (p_match(p, TOK_RPAREN)) return seq; /* () */
    Node *first = p_check(p, TOK_STAR) ? parse_star_item(p) : parse_pattern(p);
    if (!first) return NULL;
    if (first->kind != N_PAT_STAR && !p_check(p, TOK_COMMA)) /* (p) is grouping */
        return p_expect_closer(p, open) ? first : NULL;
    if (!parse_seq_items(p, seq, TOK_RPAREN, first) || !p_expect_closer(p, open)) return NULL;
    return seq;
}

static Node *parse_dict_pattern(Parser *p) {
    const Token *open = p_advance(p);
    Node *d = p_node(p, N_PAT_DICT, open);
    while (!p_check(p, TOK_RBRACE)) {
        if (p_check(p, TOK_STAR_STAR)) {
            p_error(p, p_peek(p), "A dict pattern can't use '**'.");
            return NULL;
        }
        Node *key;
        if (p_check(p, TOK_NAME)) {
            int dots;
            key = dotted_name(p, &dots);
            if (key && dots == 0) {
                p_error_at(p, key->line, key->col, key->span,
                           "Dict pattern keys must be literals or dotted names like Mood.HAPPY.");
                return NULL;
            }
        } else {
            key = literal_value(p);
        }
        if (!key || !p_expect(p, TOK_COLON, "':' after the dict key")) return NULL;
        Node *val = parse_pattern(p);
        if (!val) return NULL;
        nodelist_push(p->arena, &d->as.list.items, key);
        nodelist_push(p->arena, &d->as.list.items, val);
        if (!p_match(p, TOK_COMMA)) break;
    }
    return p_expect_closer(p, open) ? d : NULL;
}

/* `cls` ( [patterns] [, name: pattern ...] ) with `cls` already parsed. */
static Node *parse_class_pattern(Parser *p, Node *cls, const Token *first) {
    const Token *open = p_advance(p);
    Node *c = p_node(p, N_PAT_CLASS, first);
    c->as.patcls.cls = cls;
    bool named = false;
    while (!p_check(p, TOK_RPAREN)) {
        if (p_check(p, TOK_NAME) && p_peek_at(p, 1)->type == TOK_COLON) {
            const Token *nm = p_advance(p);
            p_advance(p);
            Node *val = parse_pattern(p);
            if (!val) return NULL;
            Node *kw = p_node(p, N_KWARG, nm);
            kw->as.kwarg.name = p_text(p, nm);
            kw->as.kwarg.value = val;
            nodelist_push(p->arena, &c->as.patcls.kwargs, kw);
            named = true;
        } else {
            if (named) {
                p_error(p, p_peek(p),
                        "Positional patterns must come before named ones, like Rect(w, h: 2).");
                return NULL;
            }
            Node *arg = parse_pattern(p);
            if (!arg) return NULL;
            nodelist_push(p->arena, &c->as.patcls.args, arg);
        }
        if (!p_match(p, TOK_COMMA)) break;
    }
    return p_expect_closer(p, open) ? c : NULL;
}

static Node *value_pattern(Parser *p, Node *v, const Token *first) {
    Node *n = p_node(p, N_PAT_VALUE, first);
    n->as.ret.value = v;
    return n;
}

static Node *parse_closed_pattern(Parser *p) {
    const Token *t = p_peek(p);
    switch (t->type) {
    case TOK_NAME: {
        const Token *next = p_peek_at(p, 1);
        if (p_is_word(t, "_") && next->type != TOK_DOT && next->type != TOK_LPAREN &&
            next->type != TOK_DOTDOT && next->type != TOK_DOTDOT_LESS) {
            p_advance(p);
            return p_node(p, N_PAT_WILD, t);
        }
        int dots;
        Node *name = dotted_name(p, &dots);
        if (!name) return NULL;
        if (p_check(p, TOK_LPAREN)) return parse_class_pattern(p, name, t);
        if (at_range_op(p)) return dots == 0 ? range_name_error(p, name) : finish_range(p, name, t);
        if (dots > 0) return value_pattern(p, name, t);
        Node *cap = p_node(p, N_PAT_CAPTURE, t);
        cap->as.name.name = name->as.name.name;
        cap->as.name.depth = cap->as.name.slot = -1;
        return cap;
    }
    case TOK_INT: case TOK_FLOAT: case TOK_MINUS: case TOK_PLUS: case TOK_STRING:
    case TOK_AWAKE: case TOK_ASLEEP: case TOK_VOID: {
        Node *v = literal_value(p);
        if (!v) return NULL;
        if (at_range_op(p)) {
            if (!is_number(v)) return not_a_pattern_at(p, v);
            return finish_range(p, v, t);
        }
        return value_pattern(p, v, t);
    }
    case TOK_LBRACKET: case TOK_LPAREN: case TOK_LBRACE: {
        if (!p_enter(p)) return NULL;
        Node *n = t->type == TOK_LBRACKET ? parse_list_pattern(p)
                  : t->type == TOK_LPAREN ? parse_paren_pattern(p) : parse_dict_pattern(p);
        p_leave(p);
        return n;
    }
    case TOK_STAR:
        p_error(p, t, "'*rest' only works inside a list pattern.");
        return NULL;
    default:
        p_error(p, t, "%s", NOT_A_PATTERN);
        return NULL;
    }
}

static Node *parse_or_pattern(Parser *p) {
    const Token *first = p_peek(p);
    Node *a = parse_closed_pattern(p);
    if (!a || !p_check(p, TOK_PIPE)) return a;
    Node *alts = p_node(p, N_PAT_OR, first);
    nodelist_push(p->arena, &alts->as.list.items, a);
    while (p_match(p, TOK_PIPE)) {
        Node *b = parse_closed_pattern(p);
        if (!b) return NULL;
        nodelist_push(p->arena, &alts->as.list.items, b);
    }
    return alts;
}

/* pattern = or_pattern [ "as" NAME ] */
Node *parse_pattern(Parser *p) {
    if (!p_enter(p)) return NULL;
    const Token *first = p_peek(p);
    Node *n = parse_or_pattern(p);
    if (n && p_check(p, TOK_AS)) {
        p_advance(p);
        const Token *nm = p_peek(p);
        if (!p_expect(p, TOK_NAME, "a name after 'as'")) {
            n = NULL;
        } else {
            Node *as = p_node(p, N_PAT_AS, first);
            as->as.pas.pattern = n;
            as->as.pas.name = p_text(p, nm);
            as->as.pas.depth = as->as.pas.slot = -1;
            n = as;
        }
    }
    p_leave(p);
    return n;
}

/* ---- capture rules ---- */

typedef struct { const char **names; int count, cap; } Names;

static bool names_has(const Names *s, const char *n) {
    for (int i = 0; i < s->count; i++)
        if (strcmp(s->names[i], n) == 0) return true;
    return false;
}

static void names_push(Parser *p, Names *s, const char *n) {
    if (s->count == s->cap) {
        int ncap = s->cap ? s->cap * 2 : 8;
        const char **nn = arena_alloc(p->arena, (size_t)ncap * sizeof(char *));
        if (s->count) memcpy(nn, s->names, (size_t)s->count * sizeof(char *));
        s->names = nn;
        s->cap = ncap;
    }
    s->names[s->count++] = n;
}

static bool add_capture(Parser *p, Names *out, const Node *at, const char *name) {
    if (names_has(out, name)) {
        p_error_at(p, at->line, at->col, at->span, "The pattern captures '%s' twice.", name);
        return false;
    }
    names_push(p, out, name);
    return true;
}

static bool same_names(const Names *a, const Names *b) {
    if (a->count != b->count) return false;
    for (int i = 0; i < a->count; i++)
        if (!names_has(b, a->names[i])) return false;
    return true;
}

/* Collects every name the pattern binds into out; false (with an error) on a
   repeated capture or an `|` whose sides bind different names. */
static bool collect_captures(Parser *p, const Node *n, Names *out) {
    switch (n->kind) {
    case N_PAT_CAPTURE: return add_capture(p, out, n, n->as.name.name);
    case N_PAT_STAR: return !n->as.name.name || add_capture(p, out, n, n->as.name.name);
    case N_PAT_AS:
        return collect_captures(p, n->as.pas.pattern, out) && add_capture(p, out, n, n->as.pas.name);
    case N_PAT_SEQ:
        for (int i = 0; i < n->as.list.items.count; i++)
            if (!collect_captures(p, n->as.list.items.items[i], out)) return false;
        return true;
    case N_PAT_DICT:
        for (int i = 1; i < n->as.list.items.count; i += 2)
            if (!collect_captures(p, n->as.list.items.items[i], out)) return false;
        return true;
    case N_PAT_CLASS:
        for (int i = 0; i < n->as.patcls.args.count; i++)
            if (!collect_captures(p, n->as.patcls.args.items[i], out)) return false;
        for (int i = 0; i < n->as.patcls.kwargs.count; i++)
            if (!collect_captures(p, n->as.patcls.kwargs.items[i]->as.kwarg.value, out)) return false;
        return true;
    case N_PAT_OR: {
        Names first = { 0 };
        for (int i = 0; i < n->as.list.items.count; i++) {
            const Node *alt = n->as.list.items.items[i];
            Names mine = { 0 };
            if (!collect_captures(p, alt, &mine)) return false;
            if (i == 0) {
                first = mine;
            } else if (!same_names(&first, &mine)) {
                p_error_at(p, alt->line, alt->col, alt->span,
                           "Both sides of '|' must capture the same names.");
                return false;
            }
        }
        for (int i = 0; i < first.count; i++)
            if (!add_capture(p, out, n, first.names[i])) return false;
        return true;
    }
    default: return true;
    }
}

static bool irrefutable(const Node *n) {
    if (n->kind == N_PAT_AS) return irrefutable(n->as.pas.pattern);
    return n->kind == N_PAT_CAPTURE || n->kind == N_PAT_WILD;
}

/* ---- match ---- */

static bool starts_statement(TokenType t) {
    switch (t) {
    case TOK_CAT: case TOK_FIXED: case TOK_THINK: case TOK_BRING_BACK: case TOK_IF: case TOK_UNLESS:
    case TOK_WHILE: case TOK_FOR: case TOK_REPEAT: case TOK_SCRATCH: case TOK_LEAP: case TOK_NAP:
    case TOK_CLAN: case TOK_BREED: case TOK_ADOPT: case TOK_INVESTIGATE: case TOK_HISS:
    case TOK_INSIST: case TOK_PRIDE: case TOK_OUTER: case TOK_SHOO: case TOK_WITH: case TOK_DEFER:
    case TOK_DROP: return true;
    default: return false;
    }
}

static bool is_assign_op(TokenType t) {
    return t == TOK_EQUAL || t == TOK_QUESTION_QUESTION_EQUAL ||
           (t >= TOK_PLUS_EQUAL && t <= TOK_GREATER_GREATER_EQUAL);
}

static Node *arrow_body_error(Parser *p, const Token *at) {
    p_error(p, at, "A '=>' case holds one expression. For anything else, use ':' and a block.");
    return NULL;
}

static Node *parse_case(Parser *p, bool is_expr) {
    const Token *kw = p_advance(p);
    Node *c = p_node(p, N_CASE, kw);
    const Token *first = p_peek(p);
    if (!(c->as.case_.pattern = parse_pattern(p))) return NULL;
    /* anything but `if`, `:` or `=>` after a pattern means it was some other expression */
    if (!p_check(p, TOK_IF) && !p_check(p, TOK_COLON) && !p_check(p, TOK_FAT_ARROW) &&
        !p_check(p, TOK_NEWLINE) && !p_check(p, TOK_EOF)) {
        p_error(p, first, "%s", NOT_A_PATTERN);
        return NULL;
    }
    Names caps = { 0 };
    if (!collect_captures(p, c->as.case_.pattern, &caps)) return NULL;
    if (p_match(p, TOK_IF) && !(c->as.case_.guard = parse_expr(p))) return NULL;
    if (p_match(p, TOK_FAT_ARROW)) {
        c->as.case_.arrow = true;
        const Token *bt = p_peek(p);
        if (starts_statement(bt->type)) return arrow_body_error(p, bt);
        if (!(c->as.case_.body = parse_expr(p))) return NULL;
        if (is_assign_op(p_type(p))) return arrow_body_error(p, bt);
        return expect_line_end(p) ? c : NULL;
    }
    if (is_expr && p_check(p, TOK_COLON)) {
        p_error(p, p_peek(p), "A match expression's cases use '=>', like case 0 => \"none\".");
        return NULL;
    }
    if (!p_expect(p, TOK_COLON, "':' or '=>' after the case pattern")) return NULL;
    return (c->as.case_.body = parse_block(p)) ? c : NULL;
}

Node *parse_match(Parser *p, bool is_expr) {
    const Token *kw = p_advance(p);
    Node *m = p_node(p, N_MATCH, kw);
    m->as.match.is_expr = is_expr;
    if (!(m->as.match.subject = parse_expr(p)) || !expect_colon(p, "the match subject") ||
        !p_expect(p, TOK_NEWLINE, "the end of the line") ||
        !p_expect(p, TOK_INDENT, "an indented block of 'case' lines"))
        return NULL;
    if (p->nest >= PARSE_MAX_NEST) {
        p_error(p, kw, "Blocks are nested too deeply (more than %d levels). "
                       "Move some of this code into a function.", PARSE_MAX_NEST); p->fatal = true;
        return NULL;
    }
    p->nest++;
    const Node *catch_all = NULL; /* the pattern of an earlier case that matches everything */
    bool ok = true;
    while (ok && !p_check(p, TOK_DEDENT) && !p_check(p, TOK_EOF)) {
        if (p_match(p, TOK_NEWLINE)) continue;
        if (!p_is_word(p_peek(p), "case")) {
            p_error(p, p_peek(p), "Only 'case' lines can go inside a match block.");
            ok = false;
        } else if (catch_all) {
            p_error_at(p, catch_all->line, catch_all->col, catch_all->span,
                       "This case matches everything, so the cases after it can never run. "
                       "Move it last, or compare with a dotted name like Mood.HAPPY.");
            ok = false;
        } else {
            Node *c = parse_case(p, is_expr);
            if (!c) {
                ok = false;
            } else {
                nodelist_push(p->arena, &m->as.match.cases, c);
                if (!c->as.case_.guard && irrefutable(c->as.case_.pattern))
                    catch_all = c->as.case_.pattern;
            }
        }
    }
    p->nest--;
    if (!ok) return NULL;
    p_match(p, TOK_DEDENT);
    if (is_expr) p->stmt_closed = true; /* the DEDENT ended the statement holding this expression */
    return m;
}
