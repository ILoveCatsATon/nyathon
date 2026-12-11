/* Clan statements: `clan Name:` followed by an indented body of fields,
 * attributes, methods and `nap`. Method bodies reuse
 * parse_think; the member checks (one name per field, no duplicates, no
 * `self`) live here. `@static`, `@property` and `@NAME.setter` are handled here
 * other decorators wrap a method in an N_DECORATED member. `think operator OP(...)` methods
 * are built by parse_operator_method. */
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "parser_internal.h"

#define MYSELF_HINT "'myself' is always available in methods \xE2\x80\x94 remove it from the parameter list."

/* A member is a field/attribute declaration, a method, or a decorated method. */
static const Node *member_func(const Node *m) { return m->kind == N_DECORATED ? m->as.deco.target : m; }

static const char *member_name(const Node *m) {
    m = member_func(m);
    if (m->kind == N_FUNC) return m->as.func.name;
    return m->as.decl.targets.items[0]->as.name.name;
}

static bool member_is_setter(const Node *m) {
    m = member_func(m);
    return m->kind == N_FUNC && m->as.func.is_setter;
}

/* A property and its setter share a name; any other repeat is an error. */
static bool check_duplicate(Parser *p, const Node *clan, const Node *m) {
    const char *name = member_name(m);
    const NodeList *ms = &clan->as.clan.members;
    for (int i = 0; i < ms->count; i++) {
        if (strcmp(member_name(ms->items[i]), name) != 0) continue;
        if (member_is_setter(ms->items[i]) != member_is_setter(m)) continue;
        const Node *at = member_func(m);
        p_error_at(p, at->line, at->col, at->span, "'%s' is defined twice in clan %s.", name,
                   clan->as.clan.name);
        return false;
    }
    return true;
}

/* `cat NAME: T [= v]`, `cat NAME = v`, `fixed NAME = v`. */
static Node *parse_member_decl(Parser *p) {
    const Token *kw = p_peek(p);
    const Token *first = p_peek_at(p, 1);
    TokenType after = p_peek_at(p, 2)->type;
    if ((first->type == TOK_NAME && after == TOK_COMMA) || first->type == TOK_LPAREN ||
        first->type == TOK_LBRACKET || first->type == TOK_LBRACE || first->type == TOK_STAR) {
        p_error(p, kw, "A clan field is one name per line, like cat x: int.");
        return NULL;
    }
    Node *d = parse_decl(p);
    if (!d) return NULL;
    if (d->as.decl.targets.count != 1 || d->as.decl.targets.items[0]->kind != N_NAME) {
        p_error_at(p, d->line, d->col, d->span, "A clan field is one name per line, like cat x: int.");
        return NULL;
    }
    if (!d->as.decl.type && !d->as.decl.value) {
        p_error_at(p, d->line, d->col, d->span,
                   "A clan field needs a type or a value, like cat x: int or cat x = 0.");
        return NULL;
    }
    return statement_end(p) ? d : NULL;
}

/* `think operator OP(params)`: `think` is current; builds the method named "operator +" etc.
 * (see clan.h op_method_name). */
static Node *parse_operator_method(Parser *p) {
    const Token *kw = p_advance(p);
    p_advance(p); /* operator */
    const Token *ot = p_peek(p);
    char name[24];
    int need = 1; /* parameters required; -1 = minus (0 or 1) */
    const char *text = NULL;
    switch (ot->type) {
    case TOK_PLUS: text = "+"; break;
    case TOK_STAR: text = "*"; break;
    case TOK_SLASH: text = "/"; break;
    case TOK_SLASH_SLASH: text = "//"; break;
    case TOK_PERCENT: text = "%"; break;
    case TOK_STAR_STAR: text = "**"; break;
    case TOK_EQUAL_EQUAL: text = "=="; break;
    case TOK_LESS: text = "<"; break;
    case TOK_MINUS: text = "-"; need = -1; break;
    case TOK_LBRACKET:
        if (p_peek_at(p, 1)->type == TOK_RBRACKET) {
            p_advance(p);
            if (p_peek_at(p, 1)->type == TOK_EQUAL) {
                p_advance(p);
                text = "[]=";
                need = 2;
            } else text = "[]";
        }
        break;
    case TOK_BANG_EQUAL:
        p_error(p, ot, "'!=' can't be defined: Nyathon derives it from 'operator =='.");
        return NULL;
    case TOK_GREATER:
    case TOK_LESS_EQUAL:
    case TOK_GREATER_EQUAL:
        p_error(p, ot, "'%s' can't be defined: Nyathon derives it from 'operator <' and 'operator =='.",
                ast_op_text(ot->type));
        return NULL;
    default: break;
    }
    if (!text) {
        int n = ot->length < 20 ? ot->length : 20;
        p_error(p, ot, "'%.*s' can't be overloaded. Operators you can define: + - * / // %% ** == < [] []= and unary -.",
                n, ot->start);
        return NULL;
    }
    int at_line = ot->line, at_col = ot->col, at_span = p_span(ot);
    p_advance(p);
    Node *fn = p_node(p, N_FUNC, kw);
    fn->as.func.is_method = true;
    fn->as.func.slot = -1;
    snprintf(name, sizeof name, "operator %s", text);
    fn->as.func.name = arena_strdup(p->arena, name, strlen(name));
    if (!parse_func_tail(p, fn)) return NULL;
    int n = fn->as.func.params.count;
    if (need == -1) {
        if (n > 1) {
            p_error_at(p, at_line, at_col, at_span,
                       "'operator -' takes no parameters (unary minus) or one (subtraction).");
            return NULL;
        }
        if (n == 0) fn->as.func.name = arena_strdup(p->arena, "operator unary -", 16);
    } else if (n != need) {
        const char *what = need == 2 ? "exactly two parameters (the key and the value)"
                           : strcmp(text, "[]") == 0 ? "exactly one parameter (the key)"
                                                     : "exactly one parameter (the other value)";
        p_error_at(p, at_line, at_col, at_span, "'operator %s' takes %s.", text, what);
        return NULL;
    }
    return fn;
}

static Node *parse_method(Parser *p) {
    bool zoom = p_check(p, TOK_ZOOM);
    if (zoom && !parse_zoom_prefix(p)) return NULL;
    const Token *nm = p_peek_at(p, 1);
    bool op = p_is_word(nm, "operator") && p_peek_at(p, 2)->type != TOK_LPAREN;
    Node *fn = op ? parse_operator_method(p) : parse_think(p);
    if (!fn) return NULL;
    if (zoom) {
        fn->as.func.is_zoom = true;
        if (strcmp(fn->as.func.name, "born") == 0) {
            p_error_at(p, fn->line, fn->col, fn->span, "'born' can't be a zoom think.");
            return NULL;
        }
        if (strncmp(fn->as.func.name, "operator ", 9) == 0) {
            p_error_at(p, fn->line, fn->col, fn->span, "An operator method can't be a zoom think.");
            return NULL;
        }
    }
    fn->as.func.is_method = true;
    fn->as.func.slot = -1;
    const NodeList *ps = &fn->as.func.params;
    for (int i = 0; i < ps->count; i++) {
        const Node *prm = ps->items[i];
        if (prm->as.param.name && strcmp(prm->as.param.name, "self") == 0) {
            p_error_at(p, prm->line, prm->col, prm->span,
                       "Nyathon uses 'myself' instead of 'self'.");
            diag_hint(p->err, MYSELF_HINT);
            return NULL;
        }
    }
    return fn;
}

/* Checks a method carrying one special decorator and sets its flags. */
static bool apply_special(Parser *p, Node *clan, Node *fn, const Node *deco, int kind,
                          const char *setter_of) {
    const NodeList *ps = &fn->as.func.params;
    if ((kind == DECO_STATIC || kind == DECO_PROPERTY) &&
        strncmp(fn->as.func.name, "operator ", 9) == 0) {
        p_error_at(p, fn->line, fn->col, fn->span, "'%s' can't be @static or @property.",
                   fn->as.func.name);
        return false;
    }
    if ((kind == DECO_STATIC || kind == DECO_PROPERTY) && strcmp(fn->as.func.name, "born") == 0) {
        p_error_at(p, fn->line, fn->col, fn->span,
                   "'born' can't be @%s: it always runs on the new object.",
                   kind == DECO_STATIC ? "static" : "property");
        return false;
    }
    if (kind == DECO_STATIC) {
        fn->as.func.is_static = true;
        return true;
    }
    if (kind == DECO_PROPERTY) {
        if (ps->count > 0) {
            p_error_at(p, fn->line, fn->col, fn->span, "A @property method takes no parameters.");
            return false;
        }
        fn->as.func.is_property = true;
        return true;
    }
    const NodeList *ms = &clan->as.clan.members;
    bool found = false;
    for (int i = 0; i < ms->count && !found; i++) {
        const Node *m = ms->items[i];
        found = m->kind == N_FUNC && m->as.func.is_property &&
                strcmp(m->as.func.name, setter_of) == 0;
    }
    if (!found) {
        p_error_at(p, deco->line, deco->col, deco->span,
                   "'@%s.setter' needs a '@property' named '%s' earlier in this clan.", setter_of,
                   setter_of);
        return false;
    }
    if (strcmp(fn->as.func.name, setter_of) != 0) {
        p_error_at(p, fn->line, fn->col, fn->span, "The setter for '%s' must also be named '%s'.",
                   setter_of, setter_of);
        return false;
    }
    if (ps->count != 1 || ps->items[0]->as.param.kind != 0) {
        p_error_at(p, fn->line, fn->col, fn->span,
                   "A setter takes exactly one parameter (the new value).");
        return false;
    }
    fn->as.func.is_setter = true;
    return true;
}

/* `@d1 @d2 think m(...)` inside a clan body. @static, @property and @NAME.setter stand
 * alone and become flags on the method; any other decorators wrap it in an N_DECORATED. */
static Node *parse_decorated_method(Parser *p, Node *clan) {
    Node *d = p_node(p, N_DECORATED, p_peek(p));
    if (!parse_decorator_lines(p, d)) return NULL;
    if (!p_check(p, TOK_THINK) && !p_check(p, TOK_ZOOM)) {
        p_error_expected(p, "a 'think' method after the decorator");
        return NULL;
    }
    Node *fn = parse_method(p);
    if (!fn) return NULL;
    const NodeList *ds = &d->as.deco.decorators;
    for (int i = 0; i < ds->count; i++) {
        const Node *e = ds->items[i];
        const char *setter_of = NULL;
        int kind = deco_special(e, &setter_of);
        if (kind == DECO_NONE) continue;
        if (ds->count > 1) {
            char t[96];
            deco_text(e, t, sizeof t);
            p_error_at(p, e->line, e->col, e->span, "'%s' can't be combined with other decorators.",
                       t);
            return NULL;
        }
        return apply_special(p, clan, fn, e, kind, setter_of) ? fn : NULL;
    }
    d->as.deco.target = fn;
    return d;
}

/* "clan" NAME ":" NEWLINE INDENT { member } DEDENT */
Node *parse_clan(Parser *p) {
    const Token *kw = p_advance(p);
    const Token *name = p_peek(p);
    if (name->type == TOK_CAT) {
        p_error(p, name, "%s", CAT_NAME_MSG);
        return NULL;
    }
    if (!p_expect(p, TOK_NAME, "a clan name after 'clan'")) return NULL;
    Node *c = p_node(p, N_CLAN, kw);
    c->as.clan.name = p_text(p, name);
    c->as.clan.slot = -1;
    if (p_check(p, TOK_LPAREN)) {
        p_advance(p);
        const Token *pt = p_peek(p);
        if (!p_expect(p, TOK_NAME, "a parent clan name")) return NULL;
        Node *par = p_node(p, N_NAME, pt);
        par->as.name.name = p_text(p, pt);
        par->as.name.depth = par->as.name.slot = -1;
        while (p_check(p, TOK_DOT)) {
            p_advance(p);
            const Token *an = p_peek(p);
            if (!p_expect(p, TOK_NAME, "a clan name after '.'")) return NULL;
            Node *a = p_node(p, N_ATTR, an);
            a->as.attr.obj = par;
            a->as.attr.attr = p_text(p, an);
            par = a;
        }
        if (p_check(p, TOK_COMMA)) {
            p_error(p, p_peek(p), "A clan can have only one parent clan (single inheritance).");
            return NULL;
        }
        if (!p_expect(p, TOK_RPAREN, "')' after the parent clan name")) return NULL;
        c->as.clan.parent = par;
    }
    if (!expect_colon(p, "the clan name")) return NULL;
    if (p->nest >= PARSE_MAX_NEST) {
        p_error(p, p_peek(p), "Blocks are nested too deeply (more than %d levels). "
                              "Move some of this code into a function.", PARSE_MAX_NEST); p->fatal = true;
        return NULL;
    }
    if (!p_expect(p, TOK_NEWLINE, "the end of the line after the clan header")) return NULL;
    if (!p_expect(p, TOK_INDENT, "an indented clan body")) return NULL;
    p->nest++;
    bool ok = true, first = true;
    while (ok && !p_check(p, TOK_DEDENT) && !p_check(p, TOK_EOF)) {
        if (p_match(p, TOK_NEWLINE)) continue;
        const Token *t = p_peek(p);
        bool was_first = first;
        first = false;
        if (was_first && doc_candidate(p, 0)) { /* the clan's help note */
            ok = parse_expr(p) && expect_line_end(p) &&
                 (c->as.clan.doc = doc_from_token(p, t)) != NULL;
            continue;
        }
        Node *m = NULL;
        switch (t->type) {
        case TOK_CAT:
        case TOK_FIXED: m = parse_member_decl(p); break;
        case TOK_THINK:
        case TOK_ZOOM: m = parse_method(p); break;
        case TOK_AT: m = parse_decorated_method(p, c); break;
        case TOK_NAP:
            p_advance(p);
            ok = expect_line_end(p);
            continue;
        default:
            p_error(p, t, "A clan body can only hold fields ('cat'/'fixed'), methods ('think') and 'nap'.");
            break;
        }
        if (!m || !check_duplicate(p, c, m)) {
            ok = false;
            break;
        }
        nodelist_push(p->arena, &c->as.clan.members, m);
    }
    p->nest--;
    if (!ok) return NULL;
    p_match(p, TOK_DEDENT);
    return c;
}

/* ---- breeds ---- */

#define BREED_LINE_MSG "A breed body can only list variants, like HAPPY or Circle(radius)."

/* One variant line: NAME | NAME = expr | NAME(f1, f2) [= expr]. */
static Node *parse_variant(Parser *p, const Node *breed) {
    const Token *nt = p_advance(p); /* a NAME (checked by the caller) */
    Node *v = p_node(p, N_VARIANT, nt);
    v->as.variant.name = p_text(p, nt);
    const NodeList *vs = &breed->as.breed.variants;
    for (int i = 0; i < vs->count; i++)
        if (strcmp(vs->items[i]->as.variant.name, v->as.variant.name) == 0) {
            p_error(p, nt, "Variant '%s' appears twice in breed %s.", v->as.variant.name,
                    breed->as.breed.name);
            return NULL;
        }
    if (p_check(p, TOK_LPAREN)) {
        p_advance(p);
        int cap = 4;
        const char **fs = arena_alloc(p->arena, size_mul((size_t)cap, sizeof(char *)));
        int n = 0;
        for (;;) {
            const Token *ft = p_peek(p);
            if (ft->type != TOK_NAME) {
                p_error(p, ft, BREED_LINE_MSG);
                return NULL;
            }
            p_advance(p);
            const char *fname = p_text(p, ft);
            for (int i = 0; i < n; i++)
                if (strcmp(fs[i], fname) == 0) {
                    p_error(p, ft, "%s has two fields named '%s'.", v->as.variant.name, fname);
                    return NULL;
                }
            if (strcmp(fname, "name") == 0 || strcmp(fname, "value") == 0) {
                p_error(p, ft, "%s can't have a field named '%s': every breed value already has .name and .value.",
                        v->as.variant.name, fname);
                return NULL;
            }
            if (n == cap) {
                const char **nf = arena_alloc(p->arena, size_mul((size_t)cap * 2, sizeof(char *)));
                memcpy(nf, fs, (size_t)n * sizeof(char *));
                fs = nf;
                cap *= 2;
            }
            fs[n++] = fname;
            if (p_match(p, TOK_COMMA)) continue;
            if (p_check(p, TOK_RPAREN)) break;
            p_error(p, p_peek(p), BREED_LINE_MSG);
            return NULL;
        }
        p_advance(p); /* ) */
        v->as.variant.fields = fs;
        v->as.variant.nfields = n;
    }
    if (p_match(p, TOK_EQUAL)) {
        if (!(v->as.variant.value = parse_expr(p))) return NULL;
    }
    if (!p_check(p, TOK_NEWLINE) && !p_check(p, TOK_EOF) && !p_check(p, TOK_DEDENT)) {
        p_error(p, p_peek(p), BREED_LINE_MSG);
        return NULL;
    }
    return expect_line_end(p) ? v : NULL;
}

/* "breed" NAME ":" NEWLINE INDENT variant { variant } DEDENT */
Node *parse_breed(Parser *p) {
    const Token *kw = p_advance(p);
    const Token *name = p_peek(p);
    if (name->type == TOK_CAT) {
        p_error(p, name, "%s", CAT_NAME_MSG);
        return NULL;
    }
    if (!p_expect(p, TOK_NAME, "a breed name after 'breed'")) return NULL;
    Node *b = p_node(p, N_BREED, kw);
    b->as.breed.name = p_text(p, name);
    b->as.breed.slot = -1;
    if (!expect_colon(p, "the breed name")) return NULL;
    if (p->nest >= PARSE_MAX_NEST) {
        p_error(p, p_peek(p), "Blocks are nested too deeply (more than %d levels). "
                              "Move some of this code into a function.", PARSE_MAX_NEST); p->fatal = true;
        return NULL;
    }
    if (!p_expect(p, TOK_NEWLINE, "the end of the line after the breed header")) return NULL;
    if (!p_check(p, TOK_INDENT)) {
        p_error(p, name, "A breed needs at least one variant.");
        return NULL;
    }
    p_advance(p);
    p->nest++;
    bool ok = true;
    while (ok && !p_check(p, TOK_DEDENT) && !p_check(p, TOK_EOF)) {
        if (p_match(p, TOK_NEWLINE)) continue;
        const Token *t = p_peek(p);
        if (t->type != TOK_NAME) {
            p_error(p, t, BREED_LINE_MSG);
            ok = false;
            break;
        }
        Node *v = parse_variant(p, b);
        if (!v) {
            ok = false;
            break;
        }
        nodelist_push(p->arena, &b->as.breed.variants, v);
    }
    p->nest--;
    if (!ok) return NULL;
    if (b->as.breed.variants.count == 0) {
        p_error(p, name, "A breed needs at least one variant.");
        return NULL;
    }
    p_match(p, TOK_DEDENT);
    return b;
}
