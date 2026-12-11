/* Backtracking regex engine. No Interp, no GC: only
 * malloc/free. The `regex` module wraps it. */
#ifndef NYA_REGEX_ENGINE_H
#define NYA_REGEX_ENGINE_H

#include <stddef.h>

enum { RX_IGNORE_CASE = 1, RX_MULTILINE = 2, RX_DOTALL = 4 };
enum { RX_SEARCH, RX_MATCH, RX_FULL }; /* anywhere / anchored at start / whole remaining text */
/* OR-ed into mode: a match that is empty AT `start` is rejected (the VM backtracks into other
 * alternatives, Python 3.7 rules for the search after an empty match); later start positions may
 * still match empty. */
#define RX_NOEMPTY 8
#define RX_STEP_LIMIT 1000000L
#define RX_MAX_NEST 200       /* groups inside groups */
#define RX_MAX_REPEAT 1000    /* largest {n,m} bound */
#define RX_MAX_PROGRAM 100000 /* instructions after expanding {n,m} */

typedef struct Regex Regex;

/* NULL on a bad pattern: err (<= 200 bytes) = the text before " (position N).",
 * *err_pos = code point index. */
Regex *regex_compile(const char *pat, size_t len, int flags, char *err, size_t errlen, int *err_pos);

/* 1 match, 0 none, -1 step limit or out of memory. caps: 2*(groups+1) byte offsets,
 * (size_t)-1 = group unset. *steps is the remaining budget, shared by the
 * caller across the start positions of one call. `start` is a byte offset on
 * a code point boundary; `^` and `\b` still look at the whole text. */
int regex_exec(const Regex *re, const char *text, size_t len, size_t start, int mode, size_t *caps, long *steps);

int regex_groups(const Regex *re);                        /* capturing groups, not counting group 0 */
const char *regex_group_name(const Regex *re, int i);     /* NULL when unnamed; i >= 1 */
int regex_group_index(const Regex *re, const char *name); /* -1 when unknown */
void regex_free(Regex *re);

#endif
