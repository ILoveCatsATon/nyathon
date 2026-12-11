#include "unit.h"
#include "diag.h"

#include <stdlib.h>

static char *slurp(FILE *f) {
    long n = ftell(f);
    rewind(f);
    char *s = malloc((size_t)n + 1);
    size_t got = fread(s, 1, (size_t)n, f);
    s[got] = 0;
    fclose(f);
    return s;
}

static char *capture(const Diag *d, const char *src, int format) {
    FILE *f = tmpfile();
    diag_print(d, src, strlen(src), f, format);
    return slurp(f);
}

static char *capture_list(const DiagList *l, const char *src, int format) {
    FILE *f = tmpfile();
    diaglist_print(l, src, strlen(src), f, format);
    return slurp(f);
}

static void run_tests(void) {
    const char *src = "cat name = 1\npurr(nam)\n";
    Diag d;
    diag_set(&d, "NameError", "t.nya", 2, 6, 3, "Undefined variable '%s'.", "nam");

    char *h = capture(&d, src, false);
    CHECK_STR(h, "HISS! NameError: Undefined variable 'nam'.\n"
                 "\n  File: t.nya\n  Line: 2\n  Column: 6\n"
                 "\n    2 | purr(nam)\n      |      ^^^\n");
    free(h);

    char *m = capture(&d, src, true);
    CHECK_STR(m, "t.nya:2:6: error: NameError: Undefined variable 'nam'.\n");
    free(m);

    diag_hint(&d, "Did you mean '%s'?", "name");
    h = capture(&d, src, false);
    CHECK(strstr(h, "'nam'.\n  Did you mean 'name'?\n\n  File:") != NULL);
    free(h);
    m = capture(&d, src, true);
    CHECK_STR(m, "t.nya:2:6: error: NameError: Undefined variable 'nam'.\n"
                 "t.nya:2:6: note: Did you mean 'name'?\n");
    free(m);

    /* tabs expand to 4 spaces; columns count code points */
    Diag t;
    diag_set(&t, "SyntaxError", "t.nya", 1, 3, 1, "x");
    h = capture(&t, "\t\xC3\xA9z\n", false);
    CHECK(strstr(h, "\n    1 |     \xC3\xA9z\n      |      ^\n")!= NULL);
    free(h);

    /* no position: no snippet */
    Diag z;
    diag_set(&z, "RuntimeError", "t.nya", 0, 0, 1, "boom");
    h = capture(&z, src, false);
    CHECK(strstr(h, "Column: 0\n") != NULL && strstr(h, "|") == NULL);
    free(h);
    diag_set(&z, "RuntimeError", "t.nya", 9, 1, 1, "boom");
    h = capture(&z, src, false);
    CHECK(strstr(h, "|") == NULL);
    free(h);

    CHECK_INT(edit_distance("nam", "name"), 1);
    CHECK_INT(edit_distance("kitten", "sitting"), 3);
    CHECK_INT(edit_distance("", "abc"), 3);
    CHECK_INT(edit_distance("nmae", "name"), 1); /* adjacent swap */
    const char *c1[] = {"name", "purr"};
    CHECK_STR(closest_name("nam", c1, 2), "name");
    const char *c2[] = {"name"};
    CHECK(closest_name("zzzz", c2, 1) == NULL);
    const char *c3[] = {"bat", "cat"};
    CHECK_STR(closest_name("rat", c3, 2), "bat");

    /* json_one */
    Diag j;
    diag_set(&j, "NameError", "t.nya", 2, 6, 3, "Undefined variable '%s'.", "nam");
    j.stage = DIAG_RESOLVE;
    char *js = capture(&j, src, ERRFMT_JSON);
    CHECK_STR(js, "{\"file\":\"t.nya\",\"line\":2,\"col\":6,\"span\":3,\"severity\":\"error\","
                  "\"kind\":\"NameError\",\"message\":\"Undefined variable 'nam'.\",\"hint\":\"\","
                  "\"stage\":\"resolve\"}\n");
    free(js);

    /* json_escape */
    Diag e;
    diag_set(&e, "NameError", "C:\\a b\\\"\xC3\xA9\".nya", 1, 1, 1, "tab\there");
    js = capture(&e, "x\n", ERRFMT_JSON);
    CHECK(strstr(js, "\"file\":\"C:\\\\a b\\\\\\\"\xC3\xA9\\\".nya\"") != NULL);
    CHECK(strstr(js, "tab\\there") != NULL);
    free(js);

    /* list_sorted_and_summary */
    const char *src3 = "aaa\nbbb\nccc\n";
    DiagList l;
    diaglist_init(&l);
    Diag a, b, c;
    diag_set(&a, "SyntaxError", "t.nya", 3, 1, 1, "third");
    diag_set(&b, "SyntaxError", "t.nya", 1, 2, 1, "first");
    diag_set(&c, "SyntaxError", "t.nya", 2, 1, 1, "second");
    diaglist_add(&l, &a, DIAG_PARSE);
    diaglist_add(&l, &b, DIAG_PARSE);
    diaglist_add(&l, &c, DIAG_PARSE);
    diaglist_sort(&l);
    char *ls = capture_list(&l, src3, ERRFMT_HUMAN);
    char *p1 = strstr(ls, "first"), *p2 = strstr(ls, "second"), *p3 = strstr(ls, "third");
    CHECK(p1 && p2 && p3 && p1 < p2 && p2 < p3);
    size_t ln = strlen(ls);
    CHECK(ln > 19 && strcmp(ls + ln - 19, "\n3 problems found.\n") == 0);
    free(ls);
    char *lm = capture_list(&l, src3, ERRFMT_MACHINE);
    CHECK(strstr(lm, "problems found") == NULL);
    free(lm);
    diaglist_free(&l);

    /* list_one_is_plain */
    diaglist_init(&l);
    diaglist_add(&l, &d, DIAG_RESOLVE);
    char *one = capture_list(&l, src, ERRFMT_HUMAN);
    char *plain = capture(&d, src, ERRFMT_HUMAN);
    CHECK_STR(one, plain);
    free(one);
    free(plain);
    diaglist_free(&l);

    /* list_cap */
    diaglist_init(&l);
    for (int i = 0; i < 105; i++) diaglist_add(&l, &a, DIAG_PARSE);
    CHECK_INT(l.count, 100);
    CHECK_INT(l.dropped, 5);
    char *cap = capture_list(&l, src3, ERRFMT_HUMAN);
    const char *tail = "(Stopped after 100 problems. Fix these first.)\n";
    size_t cl = strlen(cap), tl = strlen(tail);
    CHECK(cl > tl && strcmp(cap + cl - tl, tail) == 0);
    free(cap);
    cap = capture_list(&l, src3, ERRFMT_JSON);
    cl = strlen(cap);
    const char *lastnl = cap + cl - 1;
    while (lastnl > cap && lastnl[-1] != '\n') lastnl--;
    CHECK(strstr(lastnl, "\"severity\":\"note\"") != NULL && strstr(lastnl, "\"stage\":\"check\"") != NULL);
    free(cap);
    diaglist_free(&l);
}

UNIT_MAIN()
