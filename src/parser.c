/* Parser core: token helpers, error reporting, and the statement level
 * (design section 5 grammar). Expressions live in parse_expr.c.
 *
 * Statements: simple statements (one line, `;`-separated, each with an
 * optional trailing `if`/`unless` modifier) and compound statements (if,
 * unless, while, until, for, repeat, investigate, with, think, decorators).
 * Not supported yet, with an honest SyntaxError: match, breed, adopt,
 * from, zoom, drop, wait_for, elder. Python keywords are plain names here;
 * at a statement start they get a "Nyathon uses ..." error only when the
 * rest of the line can't be using them as a name (see python_habit).
 */
#include "parser.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"
#include "parser_internal.h"

/* ---- tokens ---- */

const Token *p_peek(const Parser *p) { return &p->toks[p->pos]; }

const Token *p_peek_at(const Parser *p, int k) {
    int i = p->pos + k;
    if (i >= p->count) i = p->count - 1;
    return &p->toks[i];
}

TokenType p_type(const Parser *p) { return p->toks[p->pos].type; }

const Token *p_advance(Parser *p) {
    const Token *t = &p->toks[p->pos];
    if (p->pos < p->count - 1) p->pos++; /* never step past EOF */
    return t;
}

bool p_check(const Parser *p, TokenType t) { return p_type(p) == t; }

bool p_match(Parser *p, TokenType t) {
    if (!p_check(p, t)) return false;
    p_advance(p);
    return true;
}

bool p_is_word(const Token *t, const char *word) {
    size_t n = strlen(word);
    return t->type == TOK_NAME && (size_t)t->length == n && memcmp(t->start, word, n) == 0;
}

/* ---- errors ---- */

int p_span(const Token *t) {
    int n = 0;
    for (int i = 0; i < t->length && t->start[i] != '\n'; i++)
        if (((unsigned char)t->start[i] & 0xC0) != 0x80) n++;
    return n < 1 ? 1 : n;
}

static void verror_at(Parser *p, int line, int col, int span, const char *fmt, va_list ap) {
    if (p->failed) return; /* the first error wins */
    char msg[sizeof p->err->message];
    vsnprintf(msg, sizeof msg, fmt, ap);
    diag_set(p->err, "SyntaxError", p->file, line, col, span, "%s", msg);
    p->failed = true;
    p->err_pos = p->pos;
}

void p_error_at(Parser *p, int line, int col, int span, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    verror_at(p, line, col, span, fmt, ap);
    va_end(ap);
}

void p_error(Parser *p, const Token *at, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    verror_at(p, at->line, at->col, p_span(at), fmt, ap);
    va_end(ap);
}

const char *p_describe(const Parser *p, const Token *t, char *buf, size_t n) {
    int idx = (int)(t - p->toks);
    if (p->end_tok >= 0 && idx >= p->end_tok) {
        if (p->end_char == ':') snprintf(buf, n, "':' (which starts the format spec)");
        else snprintf(buf, n, "'%c'", p->end_char);
        return buf;
    }
    switch (t->type) {
    case TOK_EOF: return "the end of the file";
    case TOK_NEWLINE: return "the end of the line";
    case TOK_INDENT: return "an indented line";
    case TOK_DEDENT: return "the end of the block";
    case TOK_STRING: return "a string";
    default: break;
    }
    /* Quote the lexeme, cut at a code-point boundary if it is long. */
    int len = t->length, max = 24;
    bool cut = false;
    if (len > max) {
        len = max;
        while (len > 0 && ((unsigned char)t->start[len] & 0xC0) == 0x80) len--;
        cut = true;
    }
    snprintf(buf, n, "'%.*s%s'", len, t->start, cut ? "..." : "");
    return buf;
}

void p_error_expected(Parser *p, const char *what) {
    char d[64];
    p_error(p, p_peek(p), "Expected %s, found %s.", what, p_describe(p, p_peek(p), d, sizeof d));
}

bool p_expect(Parser *p, TokenType t, const char *what) {
    if (p_match(p, t)) return true;
    p_error_expected(p, what);
    return false;
}

static TokenType closer_for(TokenType opener) {
    switch (opener) {
    case TOK_LPAREN: return TOK_RPAREN;
    case TOK_LBRACKET:
    case TOK_QUESTION_BRACKET: return TOK_RBRACKET;
    case TOK_LBRACE: return TOK_RBRACE;
    default: return TOK_EOF;
    }
}

static const char *closer_text(TokenType closer) {
    return closer == TOK_RPAREN ? ")" : closer == TOK_RBRACKET ? "]" : "}";
}

static const char *opener_text(TokenType opener) {
    return opener == TOK_LPAREN ? "(" : opener == TOK_LBRACE ? "{"
         : opener == TOK_QUESTION_BRACKET ? "?[" : "[";
}

static bool is_line_end(TokenType t) {
    return t == TOK_NEWLINE || t == TOK_EOF || t == TOK_DEDENT || t == TOK_INDENT;
}

bool p_expect_closer(Parser *p, const Token *opener) {
    TokenType want = closer_for(opener->type);
    NYA_ASSERT(want != TOK_EOF);
    if (p_match(p, want)) return true;
    const Token *t = p_peek(p);
    bool synthetic = p->end_tok >= 0 && p->pos >= p->end_tok;
    char d[64];
    if (!synthetic && is_line_end(t->type)) {
        p_error(p, opener, "Unclosed '%s'.", opener_text(opener->type));
    } else if (!synthetic && (t->type == TOK_RPAREN || t->type == TOK_RBRACKET || t->type == TOK_RBRACE)) {
        p_error(p, t, "Expected '%s' to close the '%s' on line %d, found '%s'.", closer_text(want),
                opener_text(opener->type), opener->line, closer_text(t->type));
    } else if (t->type == TOK_IF && !synthetic) {
        p_error(p, t, "A conditional expression needs an 'else' here: x if c else y.");
    } else {
        p_error(p, t, "Expected ',' or '%s', found %s.", closer_text(want), p_describe(p, t, d, sizeof d));
    }
    return false;
}

static void too_deep(Parser *p, const Token *at) {
    p_error(p, at, "This expression is nested too deeply (more than %d levels). "
                   "Split it into smaller parts.", PARSE_MAX_NEST); p->fatal = true;
}

bool p_enter(Parser *p) {
    if (p->nest >= PARSE_MAX_NEST) {
        too_deep(p, p_peek(p));
        return false;
    }
    p->nest++;
    return true;
}

void p_leave(Parser *p) { p->nest--; }

/* p->hw is the chain height of the operand being built: each link adds one on
   top of max(height of its left side, height of its right operand). A chain
   starts its own count at 0 (so sibling list items or arguments don't add up)
   and p_chain_end merges its height back into the enclosing count, so a chain
   nested as the first operand of another still counts toward the total. */
ChainMark p_chain_begin(Parser *p) {
    ChainMark m = { p->hw };
    p->hw = 0;
    return m;
}

bool p_chain_link(Parser *p, const Token *at) {
    if (++p->hw > PARSE_MAX_CHAIN) {
        p_error(p, at, "This expression is too long (more than %d operators in a row). "
                       "Split it into smaller parts.", PARSE_MAX_CHAIN); p->fatal = true;
        return false;
    }
    return true;
}

void p_chain_end(Parser *p, ChainMark m) {
    if (m.saved_hw > p->hw) p->hw = m.saved_hw;
}

/* ---- nodes ---- */

Node *p_node(Parser *p, NodeKind k, const Token *at) {
    Node *n = ast_new(p->arena, k, at->line, at->col, p_span(at));
    if (k == N_NAME) {
        n->as.name.depth = -1;
        n->as.name.slot = -1;
    }
    return n;
}

char *p_text(Parser *p, const Token *t) { return arena_strdup(p->arena, t->start, (size_t)t->length); }

/* ---- unclosed brackets ---- */

/* The lexer ignores newlines inside an unclosed bracket, so the rest of the
   file joins one logical line and the first error lands somewhere after the
   opener. If an opener before that error is never closed, report it instead
   (the innermost such opener). Mismatched closers are left to the parser. */
static bool find_unclosed(Parser *p, Diag *out) {
    bool found = false;
    int *stack = malloc(size_mul((size_t)p->count, sizeof(int)));
    if (!stack) buf_oom();
    int sp = 0;
    bool mismatch = false;
    for (int i = 0; i < p->count && !mismatch; i++) {
        TokenType t = p->toks[i].type;
        if (closer_for(t) != TOK_EOF) stack[sp++] = i;
        else if (t == TOK_RPAREN || t == TOK_RBRACKET || t == TOK_RBRACE) {
            if (sp > 0 && closer_for(p->toks[stack[sp - 1]].type) == t) sp--;
            else mismatch = true;
        }
    }
    if (!mismatch) {
        for (int k = sp - 1; k >= 0; k--) {
            if (stack[k] <= p->err_pos) {
                const Token *o = &p->toks[stack[k]];
                diag_set(out, "SyntaxError", p->file, o->line, o->col, p_span(o),
                         "Unclosed '%s'.", opener_text(o->type));
                found = true;
                break;
            }
        }
    }
    free(stack);
    return found;
}

static void report_unclosed(Parser *p) {
    Diag u;
    if (find_unclosed(p, &u)) *p->err = u;
}


/* ---- collect mode: recovery after a broken statement (parse_program_all) ---- */

/* `i` is at an INDENT: the index after its matching DEDENT (or at EOF). */
static int skip_block_toks(const Token *t, int count, int i) {
    int depth = 0;
    while (i < count && t[i].type != TOK_EOF) {
        if (t[i].type == TOK_INDENT) depth++;
        else if (t[i].type == TOK_DEDENT && --depth == 0) return i + 1;
        i++;
    }
    return i;
}

/* One line (up to and including its NEWLINE at INDENT depth 0). Stops at EOF, or before a DEDENT
   that would take the depth below 0 (it belongs to the enclosing block). */
static int skip_line_toks(const Token *t, int count, int i) {
    int depth = 0;
    while (i < count && t[i].type != TOK_EOF) {
        TokenType k = t[i].type;
        if (k == TOK_INDENT) depth++;
        else if (k == TOK_DEDENT) {
            if (depth == 0) return i;
            depth--;
        } else if (k == TOK_NEWLINE && depth == 0) return i + 1;
        i++;
    }
    return i;
}

/* A line plus the indented block that follows it, if any. */
static int skip_line_and_block(const Token *t, int count, int i) {
    i = skip_line_toks(t, count, i);
    if (i < count && t[i].type == TOK_INDENT) i = skip_block_toks(t, count, i);
    return i;
}

int p_skip_statement(const Token *toks, int count, int start) {
    int i = start;
    if (i >= count || toks[i].type == TOK_EOF) return i;
    if (toks[i].type == TOK_INDENT) return skip_block_toks(toks, count, i); /* "indented more" error */
    while (i < count && toks[i].type == TOK_AT) i = skip_line_toks(toks, count, i); /* decorator lines */
    i = skip_line_and_block(toks, count, i);
    /* elif/else/catch/always clauses belong to the broken compound statement */
    while (i < count && (toks[i].type == TOK_ELIF || toks[i].type == TOK_ELSE ||
                         toks[i].type == TOK_CATCH || toks[i].type == TOK_ALWAYS))
        i = skip_line_and_block(toks, count, i);
    return i;
}

/* The statement that began at token `start` failed (p->failed is set). Collect mode records the error
   and skips the statement: returns true to carry on with the next one, false to stop parsing (the error
   is recorded, or already was by an inner loop). Never called in first-error mode. */
static bool collect_failure(Parser *p, int start, int saved_nest, int saved_hw) {
    if (p->stopped) return false;
    Diag u;
    if (find_unclosed(p, &u)) {
        diaglist_add(p->all, &u, DIAG_PARSE);
        p->fatal = true;
    } else if (p->fatal) {
        diaglist_add(p->all, p->err, DIAG_PARSE);
    } else {
        diaglist_add(p->all, p->err, DIAG_PARSE);
        int next = p_skip_statement(p->toks, p->count, start);
        if (next <= start) next = start + 1; /* always make progress */
        if (next > p->count - 1) next = p->count - 1; /* never past EOF */
        p->pos = next;
        p->failed = false;
        p->nest = saved_nest;
        p->hw = saved_hw;
        p->stmt_closed = false;
        p->end_tok = -1;
        return true;
    }
    p->stopped = true;
    return false;
}

/* ---- statements ---- */

static bool parse_statement(Parser *p, NodeList *out);
static bool parse_simple_stmts(Parser *p, NodeList *out);
static Node *parse_adopt(Parser *p);
static Node *parse_from(Parser *p);

static bool at_line_end(const Parser *p) { return p_check(p, TOK_NEWLINE) || p_check(p, TOK_EOF); }

/* End of a simple statement's own text: the line, a `;`, or a trailing modifier. */
static bool at_simple_end(const Parser *p) {
    return at_line_end(p) || p_check(p, TOK_SEMICOLON) || p_check(p, TOK_IF) || p_check(p, TOK_UNLESS);
}

bool expect_line_end(Parser *p) {
    if (p_match(p, TOK_NEWLINE) || p_check(p, TOK_EOF)) return true;
    p_error_expected(p, "the end of the line");
    return false;
}

/* The end of a simple statement or `=>` body: a line end, or nothing when a match
   expression's DEDENT already ended it. */
bool statement_end(Parser *p) {
    if (p->stmt_closed) {
        p->stmt_closed = false;
        return true;
    }
    return expect_line_end(p);
}

bool expect_colon(Parser *p, const char *after) {
    char what[64];
    snprintf(what, sizeof what, "':' after %s", after);
    return p_expect(p, TOK_COLON, what);
}

static bool is_aug_op(TokenType t) {
    return (t >= TOK_PLUS_EQUAL && t <= TOK_GREATER_GREATER_EQUAL) || t == TOK_QUESTION_QUESTION_EQUAL;
}

static bool push_stmt(Parser *p, NodeList *out, Node *n) {
    if (!n) return false;
    nodelist_push(p->arena, out, n);
    return true;
}

/* ---- lookahead over the current logical line ---- */

/* Index of the NEWLINE (or EOF) that ends the logical line holding the
   current token. The lexer joins bracketed lines, so this is the real end. */
static int line_end_index(const Parser *p) {
    int i = p->pos;
    while (p->toks[i].type != TOK_NEWLINE && p->toks[i].type != TOK_EOF) i++;
    return i;
}

static bool line_ends_with_colon(const Parser *p) {
    int e = line_end_index(p);
    return e > p->pos && p->toks[e - 1].type == TOK_COLON;
}

/* `match` is a soft keyword: it starts a match statement or expression only when its
   line ends with ':' and an indented block follows. */
bool at_match_form(const Parser *p) {
    if (!p_is_word(p_peek(p), "match")) return false;
    int e = line_end_index(p);
    return e > p->pos + 1 && p->toks[e - 1].type == TOK_COLON && p->toks[e].type == TOK_NEWLINE &&
           e + 1 < p->count && p->toks[e + 1].type == TOK_INDENT;
}

/* ---- Python habits ---- */

typedef struct { const char *old, *now; bool alone; } Habit;

/* alone: also a habit when the word is the whole statement (`break`). */
static const Habit HABITS[] = {
    { "def", "think", false },       { "return", "bring_back", true },
    { "class", "clan", false },      { "import", "adopt", false },
    { "try", "investigate", false }, { "except", "catch", false },
    { "finally", "always", false },  { "raise", "hiss", true },
    { "pass", "nap", true },         { "break", "scratch", true },
    { "continue", "leap", true },    { "global", "pride", false },
    { "nonlocal", "outer", false },  { "yield", "drop", false },
    { "del", "shoo", false },        { "assert", "insist", false },
    { "async", "zoom", false },      { "await", "wait_for", false },
};

/* Can toks[pos + k] start an operand but not continue an expression after a
   plain name? (`def f`, `return x`; but not `return(x)` or `return - 1`.) */
static bool starts_operand(const Parser *p, int k) {
    switch (p_peek_at(p, k)->type) {
    case TOK_NAME: case TOK_INT: case TOK_FLOAT: case TOK_STRING: case TOK_AWAKE:
    case TOK_ASLEEP: case TOK_VOID: case TOK_MYSELF: case TOK_ELDER: case TOK_KITTEN:
    case TOK_LBRACE: case TOK_TILDE: case TOK_WAIT_FOR:
        return true;
    case TOK_NOT: return p_peek_at(p, k + 1)->type != TOK_IN;
    default: return false;
    }
}

/* Python words are ordinary names in Nyathon. At a statement start, report
   one only when what follows can't be a statement using it as a name:
   an operand right after it, a line ending in ':', or (for `break` and the
   like) the word alone. Returns true after reporting. */
static bool python_habit(Parser *p) {
    const Token *t = p_peek(p);
    for (size_t i = 0; i < sizeof HABITS / sizeof HABITS[0]; i++) {
        const Habit *h = &HABITS[i];
        if (!p_is_word(t, h->old)) continue;
        TokenType next = p_peek_at(p, 1)->type;
        bool alone = next == TOK_NEWLINE || next == TOK_EOF || next == TOK_SEMICOLON;
        if (starts_operand(p, 1) || line_ends_with_colon(p) || (h->alone && alone)) {
            p_error(p, t, "Nyathon uses '%s' instead of '%s'.", h->now, h->old);
            return true;
        }
        return false;
    }
    return false;
}

/* ---- targets and values ---- */

static bool check_lone_star(Parser *p, const NodeList *ts) {
    if (ts->count != 1 || ts->items[0]->kind != N_STARRED) return true;
    const Node *s = ts->items[0];
    p_error_at(p, s->line, s->col, s->span,
               "A starred target needs other targets beside it, like first, *rest = xs.");
    return false;
}

/* `cat`/`fixed` create variables: names, *name, and tuple/list/dict patterns. */
static bool check_decl_target(Parser *p, const Node *n, const char *word) {
    switch (n->kind) {
    case N_NAME: case N_STARRED: case N_DICT_PATTERN_TARGET: return true;
    case N_TUPLE: case N_LIST:
        for (int i = 0; i < n->as.list.items.count; i++)
            if (!check_decl_target(p, n->as.list.items.items[i], word)) return false;
        return true;
    default:
        p_error_at(p, n->line, n->col, n->span,
                   "'%s' creates variables, so it needs names here. "
                   "To set an attribute or item, leave out '%s'.", word, word);
        return false;
    }
}

/* One parsed expression list as a value: the item itself, or a bare tuple. */
static Node *exprs_value(Parser *p, const NodeList *items, bool trailing) {
    Node *first = items->items[0];
    if (items->count == 1 && !trailing) {
        if (first->kind == N_STARRED) {
            p_error_at(p, first->line, first->col, first->span,
                       "A starred item needs a tuple here; add a comma: *x,");
            return NULL;
        }
        return first;
    }
    Node *tup = ast_new(p->arena, N_TUPLE, first->line, first->col, first->span);
    tup->as.list.items = *items;
    return tup;
}

static Node *parse_value(Parser *p) {
    if (at_match_form(p)) return parse_match(p, true); /* the whole right side */
    NodeList items = { 0 };
    bool trailing;
    if (!parse_expr_list(p, &items, &trailing)) return NULL;
    return exprs_value(p, &items, trailing);
}

/* ---- simple statements ---- */

Node *parse_decl(Parser *p) {
    const Token *kw = p_advance(p);
    bool fixed = kw->type == TOK_FIXED;
    const char *word = fixed ? "fixed" : "cat";
    TokenType t = p_type(p);
    if (!fixed && (t == TOK_EQUAL || is_aug_op(t) || t == TOK_DOT || t == TOK_QUESTION_DOT ||
                   t == TOK_COLON_EQUAL)) {
        p_error(p, kw, "%s", CAT_NAME_MSG); /* `cat = 1`: cat used as a name */
        return NULL;
    }
    if (t != TOK_NAME && t != TOK_LPAREN && t != TOK_LBRACKET && t != TOK_LBRACE &&
        t != TOK_STAR && t != TOK_CAT) {
        char what[48];
        snprintf(what, sizeof what, "a variable name after '%s'", word);
        p_error_expected(p, what);
        return NULL;
    }
    Node *d = p_node(p, N_DECL, kw);
    d->as.decl.fixed = fixed;
    NodeList *ts = &d->as.decl.targets;
    if (!parse_targets(p, ts) || !check_lone_star(p, ts)) return NULL;
    for (int i = 0; i < ts->count; i++)
        if (!check_decl_target(p, ts->items[i], word)) return NULL;
    if (p_match(p, TOK_COLON) && !(d->as.decl.type = parse_type(p))) return NULL;
    if (p_match(p, TOK_EQUAL)) {
        if (!(d->as.decl.value = parse_value(p))) return NULL;
    } else if (fixed) {
        p_error(p, kw, "A fixed value needs '=' and a value.");
        return NULL;
    } else if (ts->count > 1 || ts->items[0]->kind != N_NAME) {
        p_error_expected(p, "'=' and a value to unpack");
        return NULL;
    }
    return d;
}

/* Expression statement, assignment or augmented assignment. */
static Node *parse_expr_stmt(Parser *p) {
    NodeList items = { 0 };
    bool trailing;
    if (!parse_expr_list(p, &items, &trailing)) return NULL;
    Node *first = items.items[0];
    if (p_check(p, TOK_EQUAL)) {
        Node *a = ast_new(p->arena, N_ASSIGN, first->line, first->col, first->span);
        NodeList *ts = &a->as.assign.targets;
        if (items.count == 1 && trailing) { /* `a, = xs` unpacks a 1-tuple */
            Node *t = check_target(p, exprs_value(p, &items, true));
            if (!t) return NULL;
            nodelist_push(p->arena, ts, t);
        } else {
            if (!check_targets(p, &items)) return NULL; /* also: at most one '*' */
            *ts = items;
        }
        if (!check_lone_star(p, ts)) return NULL;
        p_advance(p);
        return (a->as.assign.value = parse_value(p)) ? a : NULL;
    }
    if (is_aug_op(p_type(p))) {
        const Token *op = p_advance(p);
        Node *t = items.count == 1 && !trailing ? check_target(p, first) : NULL;
        if (t && t->kind != N_NAME && t->kind != N_ATTR && t->kind != N_INDEX && t->kind != N_SLICE)
            t = NULL;
        if (!t) {
            p_error(p, op, "'%.*s' needs one name, attribute or item on its left, like x += 1.",
                    op->length, op->start);
            return NULL;
        }
        Node *n = p_node(p, N_AUG_ASSIGN, op);
        n->as.bin.op = op->type;
        n->as.bin.a = t;
        return (n->as.bin.b = parse_expr(p)) ? n : NULL;
    }
    Node *v = exprs_value(p, &items, trailing);
    if (!v) return NULL;
    Node *s = ast_new(p->arena, N_EXPR_STMT, v->line, v->col, v->span);
    s->as.ret.value = v;
    return s;
}

static Node *parse_names(Parser *p, NodeKind k) {
    Node *n = p_node(p, k, p_advance(p));
    do {
        const Token *name = p_peek(p);
        if (!p_expect(p, TOK_NAME, "a variable name")) return NULL;
        Node *nm = p_node(p, N_NAME, name);
        nm->as.name.name = p_text(p, name);
        nodelist_push(p->arena, &n->as.names.names, nm);
    } while (p_match(p, TOK_COMMA));
    return n;
}

static Node *parse_shoo(Parser *p) {
    Node *n = p_node(p, N_SHOO, p_advance(p));
    NodeList *ts = &n->as.names.names;
    if (!parse_targets(p, ts)) return NULL;
    for (int i = 0; i < ts->count; i++) {
        const Node *t = ts->items[i];
        if (t->kind != N_NAME && t->kind != N_ATTR && t->kind != N_INDEX && t->kind != N_SLICE) {
            p_error_at(p, t->line, t->col, t->span,
                       "shoo removes a name, attribute or item, like shoo d[\"key\"].");
            return NULL;
        }
    }
    return n;
}

static Node *parse_simple_core(Parser *p) {
    const Token *t = p_peek(p);
    Node *n;
    switch (t->type) {
    case TOK_CAT:
    case TOK_FIXED: return parse_decl(p);
    case TOK_BRING_BACK:
        n = p_node(p, N_RETURN, p_advance(p));
        if (!at_simple_end(p) && !(n->as.ret.value = parse_value(p))) return NULL;
        return n;
    case TOK_HISS:
        n = p_node(p, N_HISS, p_advance(p));
        if (!at_simple_end(p) && !(n->as.ret.value = parse_expr(p))) return NULL;
        return n;
    case TOK_SCRATCH:
    case TOK_LEAP:
        n = p_node(p, t->type == TOK_SCRATCH ? N_SCRATCH : N_LEAP, p_advance(p));
        if (p_check(p, TOK_NAME)) n->as.jump.label = p_text(p, p_advance(p));
        return n;
    case TOK_NAP: return p_node(p, N_NAP, p_advance(p));
    case TOK_INSIST:
        n = p_node(p, N_INSIST, p_advance(p));
        if (!(n->as.insist.cond = parse_expr(p))) return NULL;
        if (p_match(p, TOK_COMMA) && !(n->as.insist.msg = parse_expr(p))) return NULL;
        return n;
    case TOK_DROP:
        n = p_node(p, N_DROP, p_advance(p));
        if (p_match(p, TOK_FROM)) {
            n->kind = N_DROP_FROM;
            if (at_simple_end(p)) {
                p_error(p, t, "'drop from' needs something to loop over, like drop from items.");
                return NULL;
            }
            return (n->as.ret.value = parse_expr(p)) ? n : NULL;
        }
        if (at_simple_end(p)) {
            p_error(p, t, "'drop' needs a value, like drop n.");
            return NULL;
        }
        return (n->as.ret.value = parse_value(p)) ? n : NULL;
    case TOK_PRIDE: return parse_names(p, N_PRIDE);
    case TOK_OUTER: return parse_names(p, N_OUTER);
    case TOK_SHOO: return parse_shoo(p);
    case TOK_DEFER:
        n = p_node(p, N_DEFER, p_advance(p));
        return (n->as.ret.value = parse_expr(p)) ? n : NULL;
    case TOK_IF: case TOK_UNLESS: case TOK_WHILE: case TOK_UNTIL: case TOK_FOR:
    case TOK_REPEAT: case TOK_INVESTIGATE: case TOK_WITH: case TOK_THINK: case TOK_AT: case TOK_CLAN:
    case TOK_BREED: case TOK_ZOOM:
        /* only reachable after ';' or a block's ':' on the same line */
        p_error(p, t, "'%.*s' starts a block, so it needs a line of its own.", t->length, t->start);
        return NULL;
    case TOK_ELIF:
        p_error(p, t, "'elif' needs an 'if' block right before it, at the same indentation.");
        return NULL;
    case TOK_ELSE:
        p_error(p, t, "'else' needs an 'if' or 'unless' block right before it, at the same indentation.");
        return NULL;
    case TOK_CATCH:
    case TOK_ALWAYS:
        p_error(p, t, "'%.*s' needs an 'investigate' block right before it, at the same indentation.",
                t->length, t->start);
        return NULL;
    case TOK_ADOPT: return parse_adopt(p);
    case TOK_FROM: return parse_from(p);
    case TOK_NAME:
        if (at_match_form(p)) {
            p_error(p, t, "'match' starts a block, so it needs a line of its own.");
            return NULL;
        }
        if (python_habit(p)) return NULL;
        return parse_expr_stmt(p);
    default: return parse_expr_stmt(p);
    }
}

/* ---- modules ---- */

/* NAME ('.' NAME)* as one arena string; NULL after a SyntaxError (`what` words the first one). */
static const char *parse_dotted_name(Parser *p, const char *what) {
    if (!p_check(p, TOK_NAME)) {
        p_error(p, p_peek(p), "%s", what);
        return NULL;
    }
    Buf b;
    buf_init(&b);
    const Token *t = p_advance(p);
    buf_append(&b, t->start, (size_t)t->length);
    while (p_check(p, TOK_DOT) && p_peek_at(p, 1)->type == TOK_NAME) {
        p_advance(p);
        t = p_advance(p);
        buf_append(&b, ".", 1);
        buf_append(&b, t->start, (size_t)t->length);
    }
    char *s = arena_strdup(p->arena, b.data, b.len);
    buf_free(&b);
    return s;
}

/* `as NAME` after a module or imported name; *alias stays NULL without `as`. */
static bool parse_as_alias(Parser *p, const char **alias) {
    if (!p_match(p, TOK_AS)) return true;
    if (!p_check(p, TOK_NAME)) {
        p_error(p, p_peek(p), "Expected a name after 'as'.");
        return false;
    }
    *alias = p_text(p, p_advance(p));
    return true;
}

/* `adopt a.b [as x]` (the current token is `adopt`). */
static Node *parse_adopt(Parser *p) {
    Node *n = p_node(p, N_ADOPT, p_advance(p));
    if (!(n->as.adopt.module = parse_dotted_name(p, "Expected a module name after 'adopt'."))) return NULL;
    return parse_as_alias(p, &n->as.adopt.alias) ? n : NULL;
}

/* `from a.b adopt name [as x], ...` or `from a.b adopt *` (the current token is `from`). */
static Node *parse_from(Parser *p) {
    Node *n = p_node(p, N_ADOPT, p_advance(p));
    n->as.adopt.is_from = true;
    if (!(n->as.adopt.module = parse_dotted_name(p, "Expected a module name after 'from'."))) return NULL;
    if (p_is_word(p_peek(p), "import")) {
        p_error(p, p_peek(p), "Nyathon uses 'adopt' instead of 'import', like: from math adopt sqrt.");
        return NULL;
    }
    if (!p_match(p, TOK_ADOPT)) {
        p_error(p, p_peek(p), "Expected 'adopt' after the module name, like: from math adopt sqrt.");
        return NULL;
    }
    if (p_check(p, TOK_STAR)) {
        const Token *star = p_advance(p);
        if (p_check(p, TOK_COMMA)) {
            p_error(p, star, "'*' must stand alone, like: from helpers adopt *.");
            return NULL;
        }
        n->as.adopt.star = true;
        return n;
    }
    for (;;) {
        if (p_check(p, TOK_STAR)) {
            p_error(p, p_peek(p), "'*' must stand alone, like: from helpers adopt *.");
            return NULL;
        }
        if (!p_check(p, TOK_NAME)) {
            p_error(p, p_peek(p), "Expected a name, or '*', after 'adopt'.");
            return NULL;
        }
        Node *item = p_node(p, N_IMPORT_NAME, p_peek(p));
        item->as.adopt.module = p_text(p, p_advance(p));
        if (!parse_as_alias(p, &item->as.adopt.alias)) return NULL;
        nodelist_push(p->arena, &n->as.adopt.names, item);
        if (!p_match(p, TOK_COMMA)) break;
    }
    return n;
}

/* simple_stmt [ ("if" | "unless") expr ]: a trailing modifier wraps the
   statement in an N_IF whose then block holds just it. */
static Node *parse_simple_stmt(Parser *p) {
    Node *s = parse_simple_core(p);
    if (!s || p->stmt_closed || (!p_check(p, TOK_IF) && !p_check(p, TOK_UNLESS))) return s;
    const Token *kw = p_advance(p);
    Node *cond = parse_expr(p);
    if (!cond) return NULL;
    if (p_check(p, TOK_ELSE)) {
        p_error(p, p_peek(p), "A trailing '%s' can't have an 'else'. Use an if block, "
                "or a conditional expression: a if c else b.", kw->type == TOK_IF ? "if" : "unless");
        return NULL;
    }
    Node *blk = ast_new(p->arena, N_BLOCK, s->line, s->col, s->span);
    nodelist_push(p->arena, &blk->as.block.stmts, s);
    Node *n = p_node(p, N_IF, kw);
    n->as.cond.cond = cond;
    n->as.cond.then = blk;
    n->as.cond.negate = kw->type == TOK_UNLESS;
    return n;
}

/* simple_stmt { ";" simple_stmt } [ ";" ] NEWLINE */
static bool parse_simple_stmts(Parser *p, NodeList *out) {
    for (;;) {
        if (!push_stmt(p, out, parse_simple_stmt(p))) return false;
        if (!p_match(p, TOK_SEMICOLON) || at_line_end(p)) break;
    }
    return statement_end(p);
}

/* ---- compound statements ---- */

/* After the ':' — simple statements on the same line, or NEWLINE INDENT
   statements DEDENT. Blocks count toward PARSE_MAX_NEST. When `doc` is not
   NULL, a leading lone string statement is a help note: it is cleaned, stored
   in *doc and removed from the block. */
Node *parse_block_doc(Parser *p, const char **doc) {
    const Token *at = p_peek(p);
    if (p->nest >= PARSE_MAX_NEST) {
        p_error(p, at, "Blocks are nested too deeply (more than %d levels). "
                       "Move some of this code into a function.", PARSE_MAX_NEST); p->fatal = true;
        return NULL;
    }
    const Token *note = NULL;
    if (doc) {
        int k = (p_check(p, TOK_NEWLINE) && p_peek_at(p, 1)->type == TOK_INDENT) ? 2 : 0;
        if (doc_candidate(p, k)) note = p_peek_at(p, k);
    }
    Node *b = p_node(p, N_BLOCK, at);
    bool ok;
    p->nest++;
    if (p_match(p, TOK_NEWLINE)) {
        ok = p_expect(p, TOK_INDENT, "an indented block");
        while (ok && !p_check(p, TOK_DEDENT) && !p_check(p, TOK_EOF)) {
            if (p_match(p, TOK_NEWLINE)) continue;
            int start = p->pos, sn = p->nest, sh = p->hw;
            ok = parse_statement(p, &b->as.block.stmts);
            if (!ok && p->all) {
                if (&p->toks[start] == note) note = NULL; /* the note itself was broken: it is not a note */
                ok = collect_failure(p, start, sn, sh);
            }
        }
        if (ok) p_match(p, TOK_DEDENT);
    } else {
        ok = parse_simple_stmts(p, &b->as.block.stmts);
    }
    p->nest--;
    if (!ok) return NULL;
    if (note && b->as.block.stmts.count > 0) {
        *doc = doc_from_token(p, note);
        if (!*doc) return NULL;
        NodeList *l = &b->as.block.stmts;
        memmove(l->items, l->items + 1, (size_t)(l->count - 1) * sizeof *l->items);
        l->count--;
    }
    return b;
}

Node *parse_block(Parser *p) { return parse_block_doc(p, NULL); }

/* Optional `named NAME` before a loop's ':'. */
static bool at_loop_label(const Parser *p) {
    return p_is_word(p_peek(p), "named") && p_peek_at(p, 1)->type == TOK_NAME;
}

static const char *parse_loop_label(Parser *p) {
    if (!at_loop_label(p)) return NULL;
    p_advance(p);
    return p_text(p, p_advance(p));
}

static bool parse_cond_block(Parser *p, Node *n) {
    return (n->as.cond.cond = parse_expr(p)) && expect_colon(p, "the condition") &&
           (n->as.cond.then = parse_block(p));
}

static Node *parse_if(Parser *p) {
    const Token *kw = p_advance(p);
    bool is_unless = kw->type == TOK_UNLESS;
    Node *n = p_node(p, N_IF, kw);
    n->as.cond.negate = is_unless;
    if (!parse_cond_block(p, n)) return NULL;
    if (is_unless && p_check(p, TOK_ELIF)) {
        p_error(p, p_peek(p), "'unless' can't have 'elif' branches; use 'if' for a chain of conditions.");
        return NULL;
    }
    Node *tail = n;
    for (int elifs = 0; p_check(p, TOK_ELIF); elifs++) {
        const Token *e = p_advance(p);
        if (elifs >= PARSE_MAX_CHAIN) { /* each elif nests one level in the tree */
            p_error(p, e, "This if statement has too many elif branches (more than %d).", PARSE_MAX_CHAIN); p->fatal = true;
            return NULL;
        }
        Node *m = p_node(p, N_IF, e);
        if (!parse_cond_block(p, m)) return NULL;
        tail->as.cond.els = m;
        tail = m;
    }
    if (p_match(p, TOK_ELSE) && !(expect_colon(p, "'else'") && (tail->as.cond.els = parse_block(p))))
        return NULL;
    return n;
}

static Node *parse_while(Parser *p) {
    const Token *kw = p_advance(p);
    Node *n = p_node(p, N_WHILE, kw);
    n->as.loop.until = kw->type == TOK_UNTIL;
    if (!(n->as.loop.cond = parse_expr(p))) return NULL;
    n->as.loop.label = parse_loop_label(p);
    if (!expect_colon(p, "the condition")) return NULL;
    return (n->as.loop.body = parse_block(p)) ? n : NULL;
}

static Node *parse_for(Parser *p) {
    Node *n = p_node(p, N_FOR, p_advance(p));
    if (!parse_targets(p, &n->as.forl.targets) || !check_lone_star(p, &n->as.forl.targets)) return NULL;
    if (!p_expect(p, TOK_IN, "'in' after the loop target")) return NULL;
    if (!(n->as.forl.iter = parse_expr(p))) return NULL;
    n->as.forl.label = parse_loop_label(p);
    if (!expect_colon(p, "the loop header")) return NULL;
    return (n->as.forl.body = parse_block(p)) ? n : NULL;
}

static Node *parse_repeat(Parser *p) {
    Node *n = p_node(p, N_REPEAT, p_advance(p));
    bool count = !p_check(p, TOK_COLON) && !at_loop_label(p) && !at_line_end(p);
    if (count && !(n->as.loop.cond = parse_expr(p))) return NULL;
    n->as.loop.label = parse_loop_label(p);
    if (!expect_colon(p, n->as.loop.cond ? "the repeat count" : "'repeat'")) return NULL;
    return (n->as.loop.body = parse_block(p)) ? n : NULL;
}

static Node *parse_try(Parser *p) {
    const Token *kw = p_advance(p);
    Node *n = p_node(p, N_TRY, kw);
    if (!expect_colon(p, "'investigate'") || !(n->as.try_.body = parse_block(p))) return NULL;
    while (p_check(p, TOK_CATCH)) {
        Node *c = p_node(p, N_CATCH, p_advance(p));
        if (!p_check(p, TOK_COLON)) {
            if (!(c->as.catch_.type = parse_type(p))) return NULL;
            if (p_match(p, TOK_AS)) {
                const Token *name = p_peek(p);
                if (!p_expect(p, TOK_NAME, "a name after 'as'")) return NULL;
                c->as.catch_.name = p_text(p, name);
                Node *nm = ast_new(p->arena, N_NAME, c->line, c->col, c->span);
                nm->as.name.name = c->as.catch_.name;
                nm->as.name.depth = nm->as.name.slot = -1;
                c->as.catch_.nm = nm;
            }
        }
        if (!expect_colon(p, "the catch clause") || !(c->as.catch_.body = parse_block(p))) return NULL;
        nodelist_push(p->arena, &n->as.try_.catches, c);
    }
    if (p_match(p, TOK_ALWAYS) && !(expect_colon(p, "'always'") && (n->as.try_.always = parse_block(p))))
        return NULL;
    if (n->as.try_.catches.count == 0 && !n->as.try_.always) {
        p_error(p, kw, "investigate needs a catch or always block.");
        return NULL;
    }
    return n;
}

static Node *parse_with(Parser *p) {
    Node *n = p_node(p, N_WITH, p_advance(p));
    do {
        Node *e = parse_expr(p), *target = NULL;
        if (!e) return NULL;
        if (p_match(p, TOK_AS)) {
            Node *t = parse_or_expr(p);
            if (!t || !(target = check_target(p, t))) return NULL;
        }
        nodelist_push(p->arena, &n->as.with.items, e);
        nodelist_push(p->arena, &n->as.with.items, target);
    } while (p_match(p, TOK_COMMA));
    if (!expect_colon(p, "the with items")) return NULL;
    return (n->as.with.body = parse_block(p)) ? n : NULL;
}

Node *parse_think(Parser *p) {
    const Token *kw = p_advance(p);
    const Token *name = p_peek(p);
    if (p_is_word(name, "operator") && p_peek_at(p, 1)->type != TOK_LPAREN) {
        p_error(p, name, "'think operator' only works inside a clan.");
        return NULL;
    }
    if (name->type == TOK_CAT) {
        p_error(p, name, "%s", CAT_NAME_MSG);
        return NULL;
    }
    if (!p_expect(p, TOK_NAME, "a function name after 'think'")) return NULL;
    Node *fn = p_node(p, N_FUNC, kw);
    fn->as.func.name = p_text(p, name);
    return parse_func_tail(p, fn);
}

/* The `zoom` keyword is current: it must be followed by `think` (the one check, shared by
 * statements and clan bodies). Consumes `zoom` on success; else a SyntaxError and false. */
bool parse_zoom_prefix(Parser *p) {
    if (p_peek_at(p, 1)->type != TOK_THINK) {
        p_error(p, p_peek(p), "'zoom' must come right before 'think', like zoom think main():.");
        return false;
    }
    p_advance(p);
    return true;
}

/* `zoom think ...` (the `zoom` keyword is current). */
Node *parse_zoom_think(Parser *p) {
    if (!parse_zoom_prefix(p)) return NULL;
    Node *fn = parse_think(p);
    if (fn) fn->as.func.is_zoom = true;
    return fn;
}

/* From the '(' of the parameters on: params, `-> T`, then `=> expr` or `: block`. */
Node *parse_func_tail(Parser *p, Node *fn) {
    if (!p_check(p, TOK_LPAREN)) {
        p_error_expected(p, "'(' after the function name");
        return NULL;
    }
    const Token *open = p_advance(p);
    if (!parse_params(p, &fn->as.func.params) || !p_expect_closer(p, open)) return NULL;
    if (p_match(p, TOK_ARROW) && !(fn->as.func.ret_type = parse_type(p))) return NULL;
    if (p_match(p, TOK_FAT_ARROW)) {
        fn->as.func.expr_body = true;
        fn->as.func.body = at_match_form(p) ? parse_match(p, true) : parse_expr(p);
        return fn->as.func.body && statement_end(p) ? fn : NULL;
    }
    if (!p_expect(p, TOK_COLON, "':' or '=>' after the function header")) return NULL;
    return (fn->as.func.body = parse_block_doc(p, &fn->as.func.doc)) ? fn : NULL;
}

/* Reads `@expr NEWLINE` lines into d->as.deco.decorators (at least one). */
bool parse_decorator_lines(Parser *p, Node *d) {
    while (p_match(p, TOK_AT)) {
        Node *e = parse_expr(p);
        if (!e) return false;
        nodelist_push(p->arena, &d->as.deco.decorators, e);
        if (!p_match(p, TOK_NEWLINE)) {
            p_error_expected(p, "the end of the line after the decorator");
            return false;
        }
    }
    return true;
}

/* `@static` / `@property` / `@NAME.setter` are syntax inside clan bodies. Returns the
 * kind (DECO_*) and, for a setter, the property name in *setter_of. */
int deco_special(const Node *e, const char **setter_of) {
    if (e->kind == N_NAME && strcmp(e->as.name.name, "static") == 0) return DECO_STATIC;
    if (e->kind == N_NAME && strcmp(e->as.name.name, "property") == 0) return DECO_PROPERTY;
    if (e->kind == N_ATTR && strcmp(e->as.attr.attr, "setter") == 0 &&
        e->as.attr.obj->kind == N_NAME) {
        if (setter_of) *setter_of = e->as.attr.obj->as.name.name;
        return DECO_SETTER;
    }
    return DECO_NONE;
}

/* "@static" / "@property" / "@lives.setter" for messages. */
void deco_text(const Node *e, char *buf, size_t n) {
    const char *so = NULL;
    int k = deco_special(e, &so);
    if (k == DECO_STATIC) snprintf(buf, n, "@static");
    else if (k == DECO_PROPERTY) snprintf(buf, n, "@property");
    else snprintf(buf, n, "@%s.setter", so ? so : "?");
}

/* { "@" expr NEWLINE } (think_def | clan_def) */
static Node *parse_decorated(Parser *p) {
    Node *d = p_node(p, N_DECORATED, p_peek(p));
    if (!parse_decorator_lines(p, d)) return NULL;
    for (int i = 0; i < d->as.deco.decorators.count; i++) {
        const Node *e = d->as.deco.decorators.items[i];
        if (deco_special(e, NULL) == DECO_NONE) continue;
        char t[96];
        deco_text(e, t, sizeof t);
        p_error_at(p, e->line, e->col, e->span, "'%s' only works on a method inside a clan.", t);
        return NULL;
    }
    switch (p_type(p)) {
    case TOK_THINK: return (d->as.deco.target = parse_think(p)) ? d : NULL;
    case TOK_CLAN: return (d->as.deco.target = parse_clan(p)) ? d : NULL;
    case TOK_ZOOM: return (d->as.deco.target = parse_zoom_think(p)) ? d : NULL;
    default:
        p_error_expected(p, "a 'think' function or a 'clan' after the decorator");
        return NULL;
    }
}

static bool parse_statement(Parser *p, NodeList *out) {
    switch (p_type(p)) {
    case TOK_IF:
    case TOK_UNLESS: return push_stmt(p, out, parse_if(p));
    case TOK_WHILE:
    case TOK_UNTIL: return push_stmt(p, out, parse_while(p));
    case TOK_FOR: return push_stmt(p, out, parse_for(p));
    case TOK_REPEAT: return push_stmt(p, out, parse_repeat(p));
    case TOK_INVESTIGATE: return push_stmt(p, out, parse_try(p));
    case TOK_WITH: return push_stmt(p, out, parse_with(p));
    case TOK_THINK: return push_stmt(p, out, parse_think(p));
    case TOK_ZOOM: return push_stmt(p, out, parse_zoom_think(p));
    case TOK_CLAN: return push_stmt(p, out, parse_clan(p));
    case TOK_BREED: return push_stmt(p, out, parse_breed(p));
    case TOK_AT: return push_stmt(p, out, parse_decorated(p));
    case TOK_NAME:
        if (at_match_form(p)) return push_stmt(p, out, parse_match(p, false));
        return parse_simple_stmts(p, out);
    case TOK_INDENT:
        p_error(p, p_peek(p), "This line is indented more than the one before it, "
                              "but nothing there starts a block.");
        return false;
    default: return parse_simple_stmts(p, out);
    }
}

/* ---- help notes ---- */

bool doc_candidate(const Parser *p, int k) {
    return p_peek_at(p, k)->type == TOK_STRING && p_peek_at(p, k + 1)->type == TOK_NEWLINE;
}

const char *doc_clean(Arena *a, const char *text, size_t len) {
    /* Margin: smallest indent among the non-blank lines after the first. */
    size_t margin = (size_t)-1;
    for (size_t i = 0; i < len;) {
        size_t j = i;
        while (j < len && text[j] != '\n') j++;
        if (i != 0) {
            size_t ind = 0;
            while (i + ind < j && (text[i + ind] == ' ' || text[i + ind] == '\t')) ind++;
            if (i + ind < j && ind < margin) margin = ind;
        }
        i = j + 1;
    }
    /* Join the lines: line 1 left-stripped, the others lose `margin` chars. */
    char *out = arena_alloc(a, len + 1);
    size_t n = 0;
    for (size_t i = 0; i <= len;) {
        size_t j = i;
        while (j < len && text[j] != '\n') j++;
        size_t s = i;
        if (i == 0) {
            while (s < j && (text[s] == ' ' || text[s] == '\t')) s++;
        } else {
            out[n++] = '\n';
            s = i + (margin < j - i ? margin : j - i);
        }
        memcpy(out + n, text + s, j - s);
        n += j - s;
        i = j + 1;
    }
    /* Blank (empty) lines at either end are dropped. */
    size_t b = 0;
    while (b < n && out[b] == '\n') b++;
    while (n > b && out[n - 1] == '\n') n--;
    memmove(out, out + b, n - b);
    out[n - b] = 0;
    return out;
}

const char *doc_from_token(Parser *p, const Token *t) {
    const char *raw = string_doc_text(p, t);
    if (!raw) {
        p_error(p, t, "Bad escape in string.");
        return NULL;
    }
    return doc_clean(p->arena, raw, strlen(raw));
}

Node *parse_program(const TokenList *t, const char *src, size_t len,
                    const char *file, Arena *a, Diag *err) {
    return parse_program_ex(t, src, len, file, a, err, true);
}

static Node *parse_program_impl(const TokenList *t, const char *file, Arena *a, Diag *err,
                                bool module_doc, DiagList *all) {
    NYA_ASSERT(t->count > 0 && t->items[t->count - 1].type == TOK_EOF);
    Parser p;
    memset(&p, 0, sizeof p);
    p.toks = t->items;
    p.count = t->count;
    p.file = file;
    p.arena = a;
    p.err = err;
    p.end_tok = -1;
    p.all = all;

    Node *prog = ast_new(a, N_PROGRAM, 1, 1, 1);
    if (module_doc) {
        while (p_match(&p, TOK_NEWLINE)) {}
        if (doc_candidate(&p, 0)) {
            const Token *note = p_peek(&p);
            /* parse it as the ordinary statement first, so a bad template still errors */
            int start = p.pos;
            bool doc_ok = parse_statement(&p, &prog->as.block.stmts);
            if (!doc_ok && all) {
                if (!collect_failure(&p, start, 0, 0)) return NULL;
                note = NULL; /* broken: not a note, and the statement is skipped */
            } else if (!doc_ok) {
                report_unclosed(&p);
                return NULL;
            }
            if (note) {
                prog->as.block.doc = doc_from_token(&p, note);
                if (!prog->as.block.doc) return NULL;
                prog->as.block.stmts.count = 0;
            }
        }
    }
    while (!p.failed && !p_check(&p, TOK_EOF)) {
        if (p_match(&p, TOK_NEWLINE)) continue;
        int start = p.pos;
        if (!parse_statement(&p, &prog->as.block.stmts)) {
            if (all && collect_failure(&p, start, 0, 0)) continue;
            break;
        }
    }
    if (all && p.stopped) return NULL;
    if (p.failed) {
        report_unclosed(&p);
        return NULL;
    }
    return prog;
}

Node *parse_program_ex(const TokenList *t, const char *src, size_t len,
                       const char *file, Arena *a, Diag *err, bool module_doc) {
    (void)src;
    (void)len;
    return parse_program_impl(t, file, a, err, module_doc, NULL);
}

Node *parse_program_all(const TokenList *t, const char *src, size_t len,
                        const char *file, Arena *a, DiagList *out) {
    (void)src;
    (void)len;
    Diag scratch; /* the parser's own first-error slot; every error is copied into *out */
    return parse_program_impl(t, file, a, &scratch, true, out);
}
