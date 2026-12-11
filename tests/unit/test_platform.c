#include "unit.h"

#include <stdlib.h>

#include "buf.h"
#include "platform.h"

static int recurse(int n) {
    volatile char pad[64];
    pad[0] = (char)n;
    if (n == 0) return pad[0];
    int r = recurse(n - 1);
    pad[1] = (char)r;
    return r + (pad[1] - r); /* keeps pad live across the call */
}

static int deep_fn(void *arg) {
    (void)arg;
    recurse(200000);
    return 42;
}

/* plat_lexical_abs: the POSIX plat_abs_path rule, pure text (so it is checked on Windows too). */
static void lexical_tests(void) {
    struct {
        const char *cwd, *p, *want;
    } rows[] = {
        {"/home/me", "a/../b/./c//d/..", "/home/me/b/c"},
        {"/home/me", "/abs/../y", "/y"},
        {"/", "..", "/"},
        {"/a/b", "../../../..", "/"},
        {"/a", "", "/a"},
        {"/a/b/", "c/", "/a/b/c"},
        {"/a", "missing/../x", "/a/x"},
        {"/a", "lnk", "/a/lnk"}, /* never resolved: a link stays the link */
        {"/a", ".", "/a"},
        {"//a//b", ".//c", "/a/b/c"},
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        char *r = plat_lexical_abs(rows[i].cwd, rows[i].p);
        CHECK_STR(r, rows[i].want);
        free(r);
    }
}

static void run_tests(void) {
    const char *path = "nya_test_tmp_t\xc3\xa9st_\xf0\x9f\x90\xb1.txt";
    FILE *f = plat_fopen(path, "wb");
    CHECK(f != NULL);
    if (f) {
        fputs("meow \xf0\x9f\x90\xb1\n", f);
        fclose(f);
    }
    size_t len = 0;
    char *text = plat_read_file(path, &len);
    CHECK(text != NULL);
    if (text) {
        CHECK_STR(text, "meow \xf0\x9f\x90\xb1\n");
        CHECK_INT(len, 10);
        free(text);
    }
    CHECK_INT(plat_remove(path), 0);
    CHECK(plat_read_file("nya_test_tmp_does_not_exist.txt", &len) == NULL);

    CHECK_INT(plat_run_big_stack(deep_fn, NULL, (size_t)256 * 1024 * 1024), 42);

    Buf b;
    buf_init(&b);
    buf_appendf(&b, "%d-%s", 7, "x");
    CHECK_STR(b.data, "7-x");
    buf_append(&b, "yz", 2);
    CHECK_STR(b.data, "7-xyz");
    buf_free(&b);

    CHECK_INT(size_add(2, 3), 5);
    CHECK_INT(size_mul(4, 5), 20);
    CHECK(plat_monotonic() >= 0.0);
    lexical_tests();
}

UNIT_MAIN()
