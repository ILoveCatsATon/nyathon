/* p_skip_statement, the statement skipper of the parser's collect mode. */
#include "unit.h"
#include "lexer.h"
#include "parser_internal.h"

#include <stdbool.h>
#include <string.h>

/* Lexes `src`, skips the statement that starts on `line`, returns the token type the skip lands on
   and (through *at_line) that token's line. */
static TokenType skip_from(const char *src, int line, int *at_line, int *idx_out, int *eof_idx, bool keep_indent) {
    TokenList toks;
    Diag err;
    if (!lex_source(src, strlen(src), "t.nya", &toks, &err)) {
        CHECK(0 && "lex failed");
        *at_line = 0;
        return TOK_EOF;
    }
    int start = 0;
    while (start < toks.count && toks.items[start].line != line) start++;
    /* the parser is past the INDENT that opens the line, unless the INDENT is the statement */
    while (!keep_indent && start < toks.count && (toks.items[start].type == TOK_INDENT || toks.items[start].type == TOK_DEDENT)) start++;
    CHECK(start < toks.count);
    int next = p_skip_statement(toks.items, toks.count, start);
    CHECK(next > start);
    CHECK(next < toks.count);
    TokenType t = toks.items[next].type;
    *at_line = toks.items[next].line;
    *idx_out = next;
    *eof_idx = toks.count - 1;
    tokens_free(&toks);
    return t;
}

static void run_tests(void) {
    int at, idx, eof;

    /* simple line to the next line */
    skip_from("x = 1 +\ny = 2\n", 1, &at, &idx, &eof, false);
    CHECK_INT(at, 2);

    /* header and its indented body are skipped whole */
    skip_from("if x\n    a\n    b\nz = 1\n", 1, &at, &idx, &eof, false);
    CHECK_INT(at, 4);

    /* if / elif / else are one broken statement */
    skip_from("if a:\n    1\nelif b:\n    2\nelse:\n    3\nz = 1\n", 1, &at, &idx, &eof, false);
    CHECK_INT(at, 7);

    /* investigate / catch / always */
    skip_from("investigate:\n    1\ncatch e:\n    2\nalways:\n    3\nz = 1\n", 1, &at, &idx, &eof, false);
    CHECK_INT(at, 7);

    /* a decorator line, the think and its body */
    skip_from("@deco\nthink f():\n    nap\nz = 1\n", 1, &at, &idx, &eof, false);
    CHECK_INT(at, 4);

    /* the last statement of a block stops before the block's DEDENT */
    TokenType t = skip_from("think f():\n    a = 1\n    b = 2\nz = 1\n", 3, &at, &idx, &eof, false);
    CHECK_INT(t, TOK_DEDENT);

    /* a nested block inside the broken statement is skipped, then the enclosing block's DEDENT */
    t = skip_from("think f():\n    if x\n        a\n        b\nz = 1\n", 2, &at, &idx, &eof, false);
    CHECK_INT(t, TOK_DEDENT);

    /* EOF right after the broken statement */
    t = skip_from("x = 1\ny = 2\n", 2, &at, &idx, &eof, false);
    CHECK_INT(t, TOK_EOF);
    CHECK_INT(idx, eof);

    /* a broken last line inside a block at the end of the file: DEDENT, then EOF */
    t = skip_from("think f():\n    a = 1\n    b = 2\n", 3, &at, &idx, &eof, false);
    CHECK_INT(t, TOK_DEDENT);

    /* an unexpected indent skips the whole indented block */
    skip_from("a = 1\n    b = 2\n    c = 3\nz = 1\n", 2, &at, &idx, &eof, true);
    CHECK_INT(at, 4);
}

UNIT_MAIN()
