/* Keeps docs/reference/syntax.md complete: every reserved word and every operator or punctuation
   token of the lexer needs a heading line "### ..." that holds it in backticks. Run from the repo root
   (build.ps1 and the Makefile run the unit programs there). */
#include "unit.h"
#include "lexer.h"
#include "token.h"

#include <stdlib.h>

#define SYNTAX_MD "docs/reference/syntax.md"

/* One entry per token of the enum TokenType in src/token.h from TOK_LPAREN to
   TOK_GREATER_GREATER_EQUAL (brackets, punctuation, operators, augmented assignment).
   A token added to the enum without an entry here fails the length check below. */
static const char *const OPERATORS[] = {
    "(", ")", "[", "]", "{", "}", ",", ":", ";", ".", "@",
    "..", "..<", "?.", "?[", "?" "?", "?" "?=", "|>", "=>", "->", ":=", "?",
    "=", "==", "!=", "<", ">", "<=", ">=",
    "+", "-", "*", "/", "//", "%", "**", "~", "&", "|", "^", "<<", ">>",
    "+=", "-=", "*=", "/=", "//=", "%=", "**=", "&=", "|=", "^=", "<<=", ">>=",
};
#define N_OPERATORS ((int)(sizeof OPERATORS / sizeof OPERATORS[0]))

/* The soft keywords also get a heading. */
static const char *const SOFT[] = {"match", "case", "by", "named", "operator"};

static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = malloc((size_t)n + 1);
    if (s && fread(s, 1, (size_t)n, f) != (size_t)n) { free(s); s = NULL; }
    if (s) s[n] = '\0';
    fclose(f);
    return s;
}

/* True when a line opens or closes a code fence (up to 3 spaces, then three backticks or three tildes). */
static bool is_fence_line(const char *line, size_t len) {
    size_t i = 0;
    while (i < len && i < 3 && line[i] == ' ') i++;
    return len - i >= 3 && (strncmp(line + i, "```", 3) == 0 || strncmp(line + i, "~~~", 3) == 0);
}

/* True when some line starting with "### " (outside code fences) contains `word` in backticks. */
static bool has_heading(const char *text, const char *word) {
    char needle[64];
    bool in_fence = false;
    snprintf(needle, sizeof needle, "`%s`", word);
    for (const char *line = text; *line;) {
        const char *eol = strchr(line, '\n');
        size_t len = eol ? (size_t)(eol - line) : strlen(line);
        if (is_fence_line(line, len)) in_fence = !in_fence;
        else if (!in_fence && len > 4 && strncmp(line, "### ", 4) == 0) {
            char *copy = malloc(len + 1);
            memcpy(copy, line, len);
            copy[len] = '\0';
            bool found = strstr(copy, needle) != NULL;
            free(copy);
            if (found) return true;
        }
        if (!eol) break;
        line = eol + 1;
    }
    return false;
}

/* A "### " line inside a code fence is example text, not a heading. */
static void test_fenced_heading(void) {
    CHECK(!has_heading("```text\n### `zzz`\n```\n", "zzz"));
    CHECK(!has_heading("~~~\n### `zzz`\n~~~\n", "zzz"));
    CHECK(has_heading("```text\nx\n```\n### `zzz`\n", "zzz"));
    CHECK(has_heading("### `zzz`\n", "zzz"));
}

static void test_covers(void) {
    char *text = read_all(SYNTAX_MD);
    CHECK(text != NULL);
    if (!text) return;

    /* The list covers the whole operator range of the enum. */
    CHECK_INT(N_OPERATORS, (int)TOK_GREATER_GREATER_EQUAL - (int)TOK_LPAREN + 1);

    int keywords = 0;
    for (size_t i = 0; lexer_keyword_at(i); i++) {
        keywords++;
        const char *kw = lexer_keyword_at(i);
        if (!has_heading(text, kw)) printf("  missing heading for keyword `%s`\n", kw);
        CHECK(has_heading(text, kw));
    }
    CHECK_INT(keywords, (int)TOK_VOID - (int)TOK_CAT + 1);

    for (int i = 0; i < N_OPERATORS; i++) {
        if (!has_heading(text, OPERATORS[i])) printf("  missing heading for operator `%s`\n", OPERATORS[i]);
        CHECK(has_heading(text, OPERATORS[i]));
    }
    for (size_t i = 0; i < sizeof SOFT / sizeof SOFT[0]; i++) {
        if (!has_heading(text, SOFT[i])) printf("  missing heading for soft keyword `%s`\n", SOFT[i]);
        CHECK(has_heading(text, SOFT[i]));
    }
    free(text);
}

static void run_tests(void) { test_fenced_heading(); test_covers(); }

UNIT_MAIN()
