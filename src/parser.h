/* Parser: tokens -> AST (design sections 5 and 6). */
#ifndef NYA_PARSER_H
#define NYA_PARSER_H

#include <stddef.h>
#include <stdbool.h>

#include "ast.h"
#include "diag.h"
#include "lexer.h"

/* Parses a whole program. All nodes live in `a`. Returns NULL and fills *err
   (a SyntaxError) on failure. `t` must come from lex_source on `src`.
   Same as parse_program_ex(..., true). */
Node *parse_program(const TokenList *t, const char *src, size_t len,
                    const char *file, Arena *a, Diag *err);

/* As parse_program. When module_doc is true, a lone string literal as the
   first statement becomes program->as.block.doc and is removed from the
   statements (a help note, never run). REPL input passes false. */
Node *parse_program_ex(const TokenList *t, const char *src, size_t len,
                       const char *file, Arena *a, Diag *err, bool module_doc);

/* Collect mode: every broken statement adds one SyntaxError to *out; returns the
   program with broken statements left out, or NULL when collection had to stop (lexer-free
   fatal: unclosed bracket, nesting limit). out->count == 0 means no syntax errors. */
Node *parse_program_all(const TokenList *t, const char *src, size_t len,
                        const char *file, Arena *a, DiagList *out);

/* Help-note cleanup, Python inspect.cleandoc rules (no tab expansion): strip
   line 1, remove the common indent of lines 2+, drop leading and trailing
   blank lines. NUL-terminated arena string. */
const char *doc_clean(Arena *a, const char *text, size_t len);

#endif
