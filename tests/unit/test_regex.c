#include "unit.h"

#include <stdlib.h>
#include <time.h>

#include "platform.h"
#include "regex_engine.h"

#define NONE ((size_t)-1)

typedef struct {
    const char *pat;
    int flags, mode;
    const char *text;
    size_t start;
    long s, e;     /* expected span, s == -1 for no match */
    long g1s, g1e; /* expected group 1 (only checked when g1s != NOG) */
} Row;

#define NOG (-2)

static const Row rows[] = {
    {"abc", 0, RX_SEARCH, "xabcx", 0, 1, 4, NOG, 0},
    {"a.c", 0, RX_SEARCH, "a\nc", 0, -1, 0, NOG, 0},
    {"a.c", RX_DOTALL, RX_SEARCH, "a\nc", 0, 0, 3, NOG, 0},
    {"[a-c]+", 0, RX_SEARCH, "zzbcaz", 0, 2, 5, NOG, 0},
    {"[^0-9]+", 0, RX_SEARCH, "12ab3", 0, 2, 4, NOG, 0},
    {"\\d{2,3}", 0, RX_SEARCH, "a12345", 0, 1, 4, NOG, 0},
    {"a{2}", 0, RX_SEARCH, "aaa", 0, 0, 2, NOG, 0},
    {"a{2,}", 0, RX_SEARCH, "aaaa", 0, 0, 4, NOG, 0},
    {"a+?", 0, RX_SEARCH, "aaa", 0, 0, 1, NOG, 0},
    {"a*?b", 0, RX_SEARCH, "aaab", 0, 0, 4, NOG, 0},
    {"a??b", 0, RX_SEARCH, "ab", 0, 0, 2, NOG, 0},
    {"(a|ab)c", 0, RX_SEARCH, "abc", 0, 0, 3, 0, 2},
    {"^b", RX_MULTILINE, RX_SEARCH, "a\nb", 0, 2, 3, NOG, 0},
    {"^b", 0, RX_SEARCH, "a\nb", 0, -1, 0, NOG, 0},
    {"a$", 0, RX_SEARCH, "a\n", 0, 0, 1, NOG, 0},
    {"a$", 0, RX_SEARCH, "a\nb", 0, -1, 0, NOG, 0},
    {"a$", RX_MULTILINE, RX_SEARCH, "a\nb", 0, 0, 1, NOG, 0},
    {"\\bcat\\b", 0, RX_SEARCH, "concat cat", 0, 7, 10, NOG, 0},
    {"\\Bcat", 0, RX_SEARCH, "cat concat", 0, 7, 10, NOG, 0},
    {"HeLLo", RX_IGNORE_CASE, RX_SEARCH, "xhello", 0, 1, 6, NOG, 0},
    {"[a-c]+", RX_IGNORE_CASE, RX_SEARCH, "xABCx", 0, 1, 4, NOG, 0},
    {"[^a]", RX_IGNORE_CASE, RX_SEARCH, "Ab", 0, 1, 2, NOG, 0},
    {"(a*)*b", 0, RX_SEARCH, "aaab", 0, 0, 4, NOG, 0},
    {"(a*)+b", 0, RX_SEARCH, "aaab", 0, 0, 4, NOG, 0},
    {"(?:a?)*b", 0, RX_SEARCH, "aab", 0, 0, 3, NOG, 0},
    {"x*", 0, RX_SEARCH, "", 0, 0, 0, NOG, 0},
    {"\xC3\xA9+", 0, RX_SEARCH, "a\xC3\xA9\xC3\xA9", 0, 1, 5, NOG, 0},
    {".", 0, RX_SEARCH, "\xC3\xA9", 0, 0, 2, NOG, 0},
    {"b", 0, RX_MATCH, "ab", 0, -1, 0, NOG, 0},
    {"b", 0, RX_MATCH, "ab", 1, 1, 2, NOG, 0},
    {"ab", 0, RX_FULL, "abc", 0, -1, 0, NOG, 0},
    {"a|ab", 0, RX_FULL, "ab", 0, 0, 2, NOG, 0},
    {"ab", 0, RX_FULL, "ab", 0, 0, 2, NOG, 0},
    {"(a)|b", 0, RX_SEARCH, "b", 0, 0, 1, -1, 0},
    {"[]a]+", 0, RX_SEARCH, "x]a]", 0, 1, 4, NOG, 0},
    {"[\\d.]+", 0, RX_SEARCH, "v3.14!", 0, 1, 5, NOG, 0},
    {"[\\D]+", 0, RX_SEARCH, "12ab3", 0, 2, 4, NOG, 0},
    {"\\w+\\s\\S", 0, RX_SEARCH, "  hi there", 0, 2, 6, NOG, 0},
    {"a\\.b\\*", 0, RX_SEARCH, "a.b*", 0, 0, 4, NOG, 0},
    {"a{,2}", 0, RX_SEARCH, "a{,2}", 0, 0, 5, NOG, 0},
    {"x{", 0, RX_SEARCH, "x{", 0, 0, 2, NOG, 0},
    {"a|", 0, RX_SEARCH, "b", 0, 0, 0, NOG, 0},
    {"(a)(b)?", 0, RX_SEARCH, "a", 0, 0, 1, 0, 1},
    {"", 0, RX_SEARCH, "abc", 2, 2, 2, NOG, 0},
};

static void run_rows(void) {
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        const Row *r = &rows[i];
        char err[256];
        int pos = 0;
        Regex *re = regex_compile(r->pat, strlen(r->pat), r->flags, err, sizeof err, &pos);
        if (!re) {
            printf("  row %zu (%s) did not compile: %s\n", i, r->pat, err);
            CHECK(re != NULL);
            continue;
        }
        size_t caps[16];
        long steps = RX_STEP_LIMIT;
        int rc = regex_exec(re, r->text, strlen(r->text), r->start, r->mode, caps, &steps);
        if (r->s < 0) {
            if (rc != 0) printf("  row %zu (%s) expected no match, got %d\n", i, r->pat, rc);
            CHECK_INT(rc, 0);
        } else {
            if (rc != 1) printf("  row %zu (%s) expected a match, got %d\n", i, r->pat, rc);
            CHECK_INT(rc, 1);
            if (rc == 1) {
                CHECK_INT(caps[0], r->s);
                CHECK_INT(caps[1], r->e);
                if (r->g1s != NOG) {
                    if (r->g1s < 0) {
                        CHECK(caps[2] == NONE && caps[3] == NONE);
                    } else {
                        CHECK_INT(caps[2], r->g1s);
                        CHECK_INT(caps[3], r->g1e);
                    }
                }
            }
        }
        regex_free(re);
    }
}

static void test_names(void) {
    char err[256];
    int pos;
    const char *p = "(?<y>\\d{4})-(?P<m>\\d\\d)(x)";
    Regex *re = regex_compile(p, strlen(p), 0, err, sizeof err, &pos);
    CHECK(re != NULL);
    if (!re) return;
    CHECK_INT(regex_groups(re), 3);
    CHECK_STR(regex_group_name(re, 1), "y");
    CHECK_STR(regex_group_name(re, 2), "m");
    CHECK(regex_group_name(re, 3) == NULL);
    CHECK(regex_group_name(re, 9) == NULL);
    CHECK_INT(regex_group_index(re, "y"), 1);
    CHECK_INT(regex_group_index(re, "m"), 2);
    CHECK_INT(regex_group_index(re, "zz"), -1);
    size_t caps[8];
    long steps = RX_STEP_LIMIT;
    const char *t = "on 2026-11x";
    CHECK_INT(regex_exec(re, t, strlen(t), 0, RX_SEARCH, caps, &steps), 1);
    CHECK_INT(caps[2], 3);
    CHECK_INT(caps[3], 7);
    CHECK_INT(caps[4], 8);
    CHECK_INT(caps[5], 10);
    CHECK(steps < RX_STEP_LIMIT);
    regex_free(re);
}

static void bad(const char *pat, size_t len, const char *msg, int at) {
    char err[256];
    int pos = -99;
    Regex *re = regex_compile(pat, len, 0, err, sizeof err, &pos);
    CHECK(re == NULL);
    if (re) {
        regex_free(re);
        return;
    }
    if (strcmp(err, msg) != 0) printf("  pattern %.20s: got \"%s\"\n", pat, err);
    CHECK_STR(err, msg);
    if (at >= 0) CHECK_INT(pos, at);
    CHECK(strlen(err) <= 200);
}

static void test_errors(void) {
#define BAD(p, m, at) bad(p, strlen(p), m, at)
    BAD("(ab", "Missing ')' to close the group", 0);
    BAD("x(ab", "Missing ')' to close the group", 1);
    BAD("ab)", "Unexpected ')'", 2);
    BAD("*a", "Nothing to repeat before '*'", 0);
    BAD("a|+", "Nothing to repeat before '+'", 2);
    BAD("(?:?)", "Nothing to repeat before '?'", 3);
    BAD("a**", "Nothing to repeat before '*'", 2);
    BAD("{3}", "Nothing to repeat before '{'", 0);
    BAD("[a-", "Missing ']' to close the character class", 0);
    BAD("[z-a]", "Bad character range 'z-a'", 1);
    BAD("(a)\\1", "Backreferences like \\1 aren't supported", 3);
    BAD("(?P<n>a)(?P=n)", "Backreferences like \\1 aren't supported", 8);
    BAD("(?=a)", "Look-ahead and look-behind aren't supported", 0);
    BAD("(?!a)", "Look-ahead and look-behind aren't supported", 0);
    BAD("(?<=a)", "Look-ahead and look-behind aren't supported", 0);
    BAD("(?<!a)", "Look-ahead and look-behind aren't supported", 0);
    BAD("\\q", "Unknown escape '\\q'", 0);
    BAD("(?<n>a)(?<n>b)", "Group name 'n' is used twice", -1);
    BAD("(?<1a>x)", "Bad group name", -1);
    BAD("(?<a", "Bad group name", -1);
    BAD("a{5000}", "Repeat count over 1000 in '{5000}'", 1);
    BAD("a{2,5000}", "Repeat count over 1000 in '{2,5000}'", 1);
    BAD("(?:a{1000}){1000}", "The pattern is too big", -1);
    BAD("(?:(?:(?:){1000}){1000}){1000}", "The pattern is too big", -1);

    char deep[1024];
    int n = 0;
    for (int i = 0; i < 201; i++) deep[n++] = '(';
    deep[n++] = 'a';
    for (int i = 0; i < 201; i++) deep[n++] = ')';
    deep[n] = 0;
    bad(deep, (size_t)n, "The pattern is nested too deeply (more than 200 groups inside each other)", 200);

    n = 0;
    for (int i = 0; i < 200; i++) deep[n++] = '(';
    deep[n++] = 'a';
    for (int i = 0; i < 200; i++) deep[n++] = ')';
    deep[n] = 0;
    char err[256];
    int pos;
    Regex *re = regex_compile(deep, (size_t)n, 0, err, sizeof err, &pos);
    CHECK(re != NULL);
    regex_free(re);
}

static void test_limits(void) {
    char err[256];
    int pos;
    size_t caps[8];

    Regex *re = regex_compile("(a+)+$", 6, 0, err, sizeof err, &pos);
    CHECK(re != NULL);
    char t30[32];
    memset(t30, 'a', 30);
    t30[30] = 'b';
    long steps = RX_STEP_LIMIT;
    CHECK_INT(regex_exec(re, t30, 31, 0, RX_SEARCH, caps, &steps), -1);
    CHECK(steps <= 0);
    regex_free(re);

    size_t N = 1000000;
    char *big = malloc(N + 2);
    memset(big, 'a', N);
    big[N] = 0;
    re = regex_compile("a*", 2, 0, err, sizeof err, &pos);
    steps = 100000000L;
    CHECK_INT(regex_exec(re, big, N, 0, RX_SEARCH, caps, &steps), 1);
    CHECK_INT(caps[0], 0);
    CHECK_INT(caps[1], N);
    regex_free(re);

    /* a search over a long text must not spend a step on every start when
     * the pattern begins with a literal */
    re = regex_compile("zq", 2, 0, err, sizeof err, &pos);
    steps = RX_STEP_LIMIT;
    CHECK_INT(regex_exec(re, big, N, 0, RX_SEARCH, caps, &steps), 0);
    regex_free(re);
    free(big);
}

static int g_coro_rc = -7;
static size_t g_coro_end;

static void coro_entry(void *arg) {
    (void)arg;
    size_t N = 200000;
    char *t = malloc(N + 2);
    for (size_t i = 0; i < N; i++) t[i] = (i % 2) ? 'b' : 'a';
    t[N] = 'c';
    char err[256];
    int pos;
    Regex *re = regex_compile("(a|b)*c", 7, 0, err, sizeof err, &pos);
    size_t caps[8];
    long steps = 100000000L;
    g_coro_rc = regex_exec(re, t, N + 1, 0, RX_SEARCH, caps, &steps);
    g_coro_end = caps[1];
    regex_free(re);
    free(t);
}

static void test_coroutine_stack(void) {
    PlatCoro *c = plat_coro_new(coro_entry, NULL, PLAT_CORO_RESERVE);
    CHECK(c != NULL);
    if (!c) return;
    while (!plat_coro_finished(c)) plat_coro_resume(c);
    CHECK_INT(g_coro_rc, 1);
    CHECK_INT(g_coro_end, 200001);
    plat_coro_free(c);
}

static void test_fix_round1(void) {
    char err[256];
    int pos;

    /* 1. the per-start register reset is not free any more */
    size_t n = 3 + 9000 * 2;
    char *pat = malloc(n + 1);
    memcpy(pat, "[x]", 3);
    for (int i = 0; i < 9000; i++) memcpy(pat + 3 + i * 2, "()", 2);
    pat[n] = 0;
    Regex *re = regex_compile(pat, n, 0, err, sizeof err, &pos);
    CHECK(re != NULL);
    if (re) {
        size_t N = 1000000;
        char *text = malloc(N);
        memset(text, 'a', N);
        size_t *caps = malloc(sizeof(size_t) * 2 * (9000 + 1));
        long steps = RX_STEP_LIMIT;
        clock_t t0 = clock();
        int rc = regex_exec(re, text, N, 0, RX_SEARCH, caps, &steps);
        double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
        CHECK(rc == 0 || rc == -1);
        if (secs >= 0.5 * UNIT_TIME_SCALE) printf("  search took %.2f s\n", secs);
        CHECK(secs < 0.5 * UNIT_TIME_SCALE);
        /* and a match after many failed starts still has clean groups */
        memcpy(text + 5, "x", 1);
        steps = RX_STEP_LIMIT;
        CHECK_INT(regex_exec(re, text, 10, 0, RX_SEARCH, caps, &steps), 1);
        CHECK_INT(caps[0], 5);
        CHECK_INT(caps[1], 6);
        CHECK_INT(caps[2], 6);
        CHECK_INT(caps[2 * 9000 + 1], 6);
        free(caps);
        free(text);
        regex_free(re);
    }
    free(pat);

    /* 2. a huge pattern is refused before any real work */
    size_t big = 5000000;
    char *lit = malloc(big);
    memset(lit, 'a', big);
    clock_t t0 = clock();
    bad(lit, big, "The pattern is too big", 0);
    CHECK((double)(clock() - t0) / CLOCKS_PER_SEC < 0.5 * UNIT_TIME_SCALE);
    free(lit);

    /* 3. group count cap and a fast duplicate scan */
    char *many = malloc(30000 * 12 + 1);
    size_t m = 0;
    for (int i = 0; i < 30000; i++) m += (size_t)sprintf(many + m, "(?<g%d>)", i);
    t0 = clock();
    bad(many, m, "The pattern is too big", -1);
    CHECK((double)(clock() - t0) / CLOCKS_PER_SEC < 0.5 * UNIT_TIME_SCALE);
    free(many);

    /* 4. a lone backslash after a range dash is just an unclosed class */
    BAD("[a-\\", "Missing ']' to close the character class", 0);
    BAD("[\\", "Missing ']' to close the character class", 0);

    /* 5. long group names work */
    char lp[200];
    int k = sprintf(lp, "(?<");
    for (int i = 0; i < 120; i++) lp[k++] = 'n';
    lp[k++] = '>';
    lp[k++] = 'a';
    lp[k++] = ')';
    lp[k] = 0;
    re = regex_compile(lp, (size_t)k, 0, err, sizeof err, &pos);
    CHECK(re != NULL);
    if (re) {
        char nm[130];
        memset(nm, 'n', 120);
        nm[120] = 0;
        CHECK_INT(regex_group_index(re, nm), 1);
        regex_free(re);
    }
}


/* RX_NOEMPTY: an empty match AT start is rejected, other alternatives are tried. */
static void test_noempty(void) {
    char err[256];
    int pos;
    size_t caps[4];
    long steps;
    Regex *re = regex_compile("|a", 2, 0, err, sizeof err, &pos);
    CHECK(re != NULL);
    steps = RX_STEP_LIMIT;
    CHECK_INT(regex_exec(re, "aa", 2, 0, RX_SEARCH, caps, &steps), 1);
    CHECK_INT(caps[1], 0);
    steps = RX_STEP_LIMIT;
    CHECK_INT(regex_exec(re, "aa", 2, 0, RX_SEARCH | RX_NOEMPTY, caps, &steps), 1);
    CHECK_INT(caps[0], 0);
    CHECK_INT(caps[1], 1);
    steps = RX_STEP_LIMIT;
    CHECK_INT(regex_exec(re, "b", 1, 0, RX_SEARCH | RX_NOEMPTY, caps, &steps), 1);
    CHECK_INT(caps[0], 1); /* empty is fine at a later position */
    steps = RX_STEP_LIMIT;
    CHECK_INT(regex_exec(re, "b", 1, 1, RX_SEARCH | RX_NOEMPTY, caps, &steps), 0);
    regex_free(re);
}
static void run_tests(void) {
    run_rows();
    test_names();
    test_errors();
    test_limits();
    test_coroutine_stack();
    test_fix_round1();
    test_noempty();
}

UNIT_MAIN()
