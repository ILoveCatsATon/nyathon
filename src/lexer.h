/* Lexer: UTF-8 source (no BOM) -> tokens with INDENT/DEDENT/NEWLINE layout. */
#ifndef NYA_LEXER_H
#define NYA_LEXER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "buf.h"
#include "diag.h"
#include "token.h"

enum { STR_RAW = 1, STR_TRIPLE = 2, STR_HAS_INTERP = 4 };

typedef struct Token {
    TokenType type;
    const char *start; int length;   /* points into source */
    int line, col;                   /* 1-based, col counts code points */
    int64_t int_value; double float_value;
    unsigned flags;                  /* STR_RAW=1, STR_TRIPLE=2, STR_HAS_INTERP=4 */
} Token;

typedef struct TokenList { Token *items; int count, cap; } TokenList;

/* On success fills *out (caller frees with tokens_free). On failure fills *err
   and leaves *out empty. `src` must outlive the tokens (they point into it). */
bool lex_source(const char *src, size_t len, const char *file, TokenList *out, Diag *err);
typedef struct LexInput {
    bool incomplete;       /* open ( [ { or an unterminated triple-quoted string at the end */
    bool last_line_colon;  /* the last logical line (outside brackets and strings) ends with a `:` token */
    bool needs_block;      /* first real token is `@` or starts a block statement: only a blank line ends the input (P6) */
} LexInput;

/* REPL input check: lexes `src` with the real lexer and reports whether more text is needed.
   A real lexing error reports incomplete = false so the parser shows it. */
LexInput lex_input_check(const char *src, size_t len);

void tokens_free(TokenList *t);
const char *lexer_keyword_at(size_t i);      /* i-th reserved word of the lexer table, NULL past the end */
const char *token_type_name(TokenType t);   /* "CAT", "NAME", "PLUS_EQUAL", ... */
void tokens_dump(const TokenList *t, FILE *out);

/* Decodes literal string text (the pieces between interpolations, without quotes
   or the r prefix) and appends the bytes to *out: escapes, "{{" -> "{", "}}" -> "}".
   Raw text is copied verbatim. On a bad escape returns false and sets *bad_offset
   to the byte offset of its backslash. A STRING token's lexeme includes the r
   prefix and quotes (1 or 3 quote chars each side); STR_TRIPLE says which. */
bool decode_string_segment(const char *s, int len, bool raw, Buf *out, int *bad_offset);

#endif
