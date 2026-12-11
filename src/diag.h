/* Diagnostics: error records, HISS-style printing, "did you mean" helpers. */
#ifndef NYA_DIAG_H
#define NYA_DIAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

typedef enum { ERRFMT_HUMAN = 0, ERRFMT_MACHINE = 1, ERRFMT_JSON = 2 } ErrFormat;
typedef enum { DIAG_LEX = 0, DIAG_PARSE, DIAG_RESOLVE, DIAG_RUN, DIAG_CHECK } DiagStage;

typedef struct Diag {
    char kind[32];    /* "SyntaxError", "NameError", ... */
    char message[512];
    char hint[256];   /* "" if none; printed as "  <hint>" under the message */
    const char *file; /* display name, as given on the command line */
    int line, col, span; /* 1-based; span = caret count, min 1 */
    DiagStage stage;     /* set by whoever prints; diag_set leaves it DIAG_LEX */
} Diag;

void diag_set(Diag *d, const char *kind, const char *file, int line, int col,
              int span, const char *fmt, ...);
void diag_hint(Diag *d, const char *fmt, ...);
void diag_print(const Diag *d, const char *source, size_t source_len, FILE *out,
                int format); /* an ErrFormat; a bool still works (true == ERRFMT_MACHINE) */
/* Writes `s` as a quoted JSON string: " \ and control chars escaped, bytes >= 0x80 as they are. */
void diag_json_string(FILE *out, const char *s);

/* A list of errors for --check. Keeps the first DIAG_CAP, counts the rest. */
#define DIAG_CAP 100
typedef struct DiagList {
    Diag *items;
    int count, cap;
    int dropped;
} DiagList;
void diaglist_init(DiagList *l);
void diaglist_add(DiagList *l, const Diag *d, DiagStage stage);
void diaglist_sort(DiagList *l); /* stable, by (line, col) */
void diaglist_print(const DiagList *l, const char *src, size_t len, FILE *out, int format);
void diaglist_free(DiagList *l);
int edit_distance(const char *a, const char *b); /* Levenshtein, case-sensitive */
/* NULL if best distance > max(1, strlen(target)/3); ties pick the first. */
const char *closest_name(const char *target, const char **candidates, int n);

#endif
