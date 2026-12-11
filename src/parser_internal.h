/* Private parser interface shared by parser.c (statements, token helpers)
 * and parse_expr.c (expressions, string templates, types, params, targets).
 *
 * Error handling: the first error wins. p_error records it (SyntaxError) and
 * sets p->failed; every parse function then returns NULL/false and callers
 * propagate that. No longjmp.
 */
#ifndef NYA_PARSER_INTERNAL_H
#define NYA_PARSER_INTERNAL_H

#include <stdbool.h>

#include "ast.h"
#include "diag.h"
#include "lexer.h"

/* Limits that keep the parser and later recursive walkers (dumper, resolver,
   evaluator) off the end of the C stack:
   - PARSE_MAX_NEST: real nesting levels (brackets, call/index openers, prefix
     operators, lambdas, ternary/walrus/`??` right sides), one count each.
   - PARSE_MAX_CHAIN: height added by left-deep operator/postfix chains
     (a + b + c, f(x).y[0]), which grow the tree without recursing. */
#define PARSE_MAX_NEST 500
#define PARSE_MAX_CHAIN 10000

typedef struct Parser {
    const Token *toks;
    int count, pos;     /* toks[count - 1] is always EOF */
    const char *file;
    Arena *arena;
    Diag *err;
    bool failed;
    int err_pos;        /* p->pos when the first error was recorded */
    int nest;           /* current nesting depth (p_enter/p_leave) */
    int hw;             /* chain height of the operand being built (see p_chain_*) */
    const Node *last_group; /* the most recent `( expr )` grouping, for pipes */
    /* Set only while parsing one `{...}` of a string template: tokens at index
       >= end_tok are synthetic and are described as `end_char`. -1 otherwise. */
    int end_tok;
    char end_char;
    bool stmt_closed;   /* a match expression just consumed its DEDENT, so the statement holding it is over */
    DiagList *all;      /* collect mode (parse_program_all): every broken statement adds its error here; NULL = first-error mode */
    bool fatal;         /* collect mode: a nesting/chain limit was hit, so recovery must stop after recording the error */
    bool stopped;       /* collect mode: the last error was recorded and parsing is unwinding; outer loops add nothing */
} Parser;

/* ---- tokens (parser.c) ---- */
const Token *p_peek(const Parser *p);
const Token *p_peek_at(const Parser *p, int k); /* k tokens ahead; clamps to EOF */
TokenType p_type(const Parser *p);
const Token *p_advance(Parser *p);              /* returns the consumed token */
bool p_check(const Parser *p, TokenType t);
bool p_match(Parser *p, TokenType t);
bool p_is_word(const Token *t, const char *word); /* NAME with exactly this text (soft keywords) */

/* ---- statements (parser.c; parse_clan.c builds on these) ---- */
Node *parse_block(Parser *p);   /* after the ':' of a compound statement */
Node *parse_block_doc(Parser *p, const char **doc); /* parse_block that lifts a leading help note into *doc */
bool doc_candidate(const Parser *p, int k);   /* tokens at +k are a lone string statement */
const char *doc_from_token(Parser *p, const Token *t); /* cleaned help note of a string token */
const char *string_doc_text(Parser *p, const Token *t); /* parse_expr.c: raw note text */
Node *parse_zoom_think(Parser *p); /* `zoom think ...` (the `zoom` keyword is current) */
bool parse_zoom_prefix(Parser *p); /* `zoom` must be followed by `think`: consumes `zoom`, or SyntaxError + false */
Node *parse_think(Parser *p);   /* `think name(params) ...` (the `think` keyword is current) */
Node *parse_func_tail(Parser *p, Node *fn); /* rest of a `think` once fn->as.func.name is set */
Node *parse_decl(Parser *p);    /* `cat`/`fixed` declaration, without its line end */
bool expect_colon(Parser *p, const char *after);
bool expect_line_end(Parser *p);
bool statement_end(Parser *p);   /* line end, or nothing when a match expression just closed the statement */
Node *parse_breed(Parser *p);   /* `breed Name:` block (parse_clan.c) */
Node *parse_clan(Parser *p);    /* `clan Name:` block (parse_clan.c) */
Node *parse_match(Parser *p, bool is_expr); /* `match` at the current token (parse_match.c) */
Node *parse_pattern(Parser *p);             /* `pattern [as NAME]` (parse_match.c) */
bool at_match_form(const Parser *p);        /* `match EXPR:` NEWLINE INDENT at the current token */
bool parse_decorator_lines(Parser *p, Node *d); /* `@expr` lines into d->as.deco.decorators */
enum { DECO_NONE, DECO_STATIC, DECO_PROPERTY, DECO_SETTER };
int deco_special(const Node *e, const char **setter_of); /* DECO_*; setter_of = the NAME of `@NAME.setter` */
void deco_text(const Node *e, char *buf, size_t n);      /* "@static", "@lives.setter" */

/* ---- collect mode (parser.c) ---- */
/* Index of the first token after the statement that begins at `start`. */
int p_skip_statement(const Token *toks, int count, int start);

/* ---- errors (parser.c) ---- */
void p_error(Parser *p, const Token *at, const char *fmt, ...);
void p_error_at(Parser *p, int line, int col, int span, const char *fmt, ...);
/* "Expected <what>, found <current token>." at the current token. */
void p_error_expected(Parser *p, const char *what);
/* Consumes a token of type t, or reports "Expected <what>, found ...". */
bool p_expect(Parser *p, TokenType t, const char *what);
/* Consumes the closer matching `opener` (an LPAREN/LBRACKET/QUESTION_BRACKET/
   LBRACE token). At the end of the line/file: "Unclosed '('." at the opener;
   at another closer: a mismatch error; otherwise "Expected ',' or ')'...". */
bool p_expect_closer(Parser *p, const Token *opener);
/* Writes a short description of t ("'+'", "the end of the line", ...). */
const char *p_describe(const Parser *p, const Token *t, char *buf, size_t n);
/* Expression nesting guard: false (and an error) when too deep. */
bool p_enter(Parser *p);
void p_leave(Parser *p);
/* Height tracking for loops that build left-deep chains (a + b + c, f(x).y[0]),
   which add tree height without recursing:
     ChainMark m = p_chain_begin(p);   before the first operand
     p_chain_link(p, op)               after each link's operand (if any) is parsed
     p_chain_end(p, m)                 when the loop is done
   p_chain_link fails (with the "too long" error) past PARSE_MAX_CHAIN. */
typedef struct { int saved_hw; } ChainMark;
ChainMark p_chain_begin(Parser *p);
bool p_chain_link(Parser *p, const Token *at);
void p_chain_end(Parser *p, ChainMark m);

/* ---- nodes (parser.c) ---- */
Node *p_node(Parser *p, NodeKind k, const Token *at); /* position and span from `at` */
char *p_text(Parser *p, const Token *t);              /* arena copy of the lexeme */
int p_span(const Token *t);                           /* caret width: code points on its first line, min 1 */

/* ---- expressions (parse_expr.c) ---- */
Node *parse_expr(Parser *p);      /* full expression: lambda, walrus, ternary, ... */
Node *parse_or_expr(Parser *p);   /* `or` level: no ternary (comprehension iter/conds) */
Node *parse_unary_operand(Parser *p); /* one unary operand: `-3`, a literal, a name with postfix (used by patterns) */
/* exprs = item { "," item } [ "," ], items being expressions or `*x`.
   Pushes the items; *trailing_comma is set when the list ends in a comma
   (so a single item still forms a tuple). Stops before `=`, `;` and the end
   of the line. The caller decides between one value and a tuple. */
bool parse_expr_list(Parser *p, NodeList *out, bool *trailing_comma);
/* "'cat' is a keyword, so it can't be a variable name. Try 'kitty'." */
extern const char *const CAT_NAME_MSG;
/* type = type_atom { "|" type_atom }; see the encoding in ast.h. */
Node *parse_type(Parser *p);
/* Parameters after an already-consumed '(' up to (not including) its ')'.
   Pushes N_PARAM nodes and validates their order. */
bool parse_params(Parser *p, NodeList *out);
/* Comma-separated targets (loops, comprehensions, `cat`/`fixed`, `shoo`),
   up to the first token that can't continue one (`in`, `=`, `:`, the end of
   the line); pushes each checked target. */
bool parse_targets(Parser *p, NodeList *out);
/* check_target on every item of a target list (replacing items in place),
   plus "Only one '*' target is allowed here." across the list. */
bool check_targets(Parser *p, NodeList *items);
/* Checks that n can be assigned to; turns a `{a, b}` set into
   N_DICT_PATTERN_TARGET. Returns n (possibly changed) or NULL after an error. */
Node *check_target(Parser *p, Node *n);

#endif
