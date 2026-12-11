#include "unit.h"
#include "buf.h"
#include "lexer.h"

#include <stdlib.h>

/* Every result stays valid until run_tests ends (freed there, so the sanitizer build sees no leak). */
static char *g_kept[64];
static int g_nkept = 0;

/* Decodes `s` (the C string is the literal text, so "\\t" is backslash + t). */
static char *dec(const char *s, bool raw, bool *ok, int *bad) {
    Buf b;
    buf_init(&b);
    *bad = -1;
    *ok = decode_string_segment(s, (int)strlen(s), raw, &b, bad);
    if (b.len == 0) buf_append(&b, "", 0);
    if (g_nkept < 64) g_kept[g_nkept++] = b.data;
    return b.data;
}

static void run_tests_body(void);
static void run_tests(void) {
    run_tests_body();
    for (int i = 0; i < g_nkept; i++) free(g_kept[i]);
    CHECK(g_nkept < 64); /* grow g_kept if this fails */
}

static void run_tests_body(void) {
    bool ok; int bad = -1;
    char *r;

    r = dec("a\\tb", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "a\tb");

    r = dec("\\u{1F431}", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "\xF0\x9F\x90\xB1");

    r = dec("{{x}}", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "{x}");

    r = dec("a\\tb\\n", true, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "a\\tb\\n");

    r = dec("\\n\\r\\\\\\\"\\'\\{\\}\\x41\\u{e9}", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "\n\r\\\"'{}A\xC3\xA9");

    r = dec("\\x41\\xe9", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "A\xC3\xA9");

    {   /* \0 yields a NUL byte */
        Buf b; buf_init(&b);
        ok = decode_string_segment("a\\0b", 4, false, &b, &bad);
        CHECK(ok); CHECK_INT(b.len, 3); CHECK(b.data[1] == '\0' && b.data[2] == 'b');
        buf_free(&b);
    }

    dec("ab\\q", false, &ok, &bad);
    CHECK(!ok); CHECK_INT(bad, 2);
    dec("\\u{D800}", false, &ok, &bad);
    CHECK(!ok); CHECK_INT(bad, 0);
    dec("x\\u{110000}", false, &ok, &bad);
    CHECK(!ok); CHECK_INT(bad, 1);
    dec("\\u{}", false, &ok, &bad);
    CHECK(!ok);
    dec("\\u{1234567}", false, &ok, &bad);
    CHECK(!ok);
    dec("\\u12", false, &ok, &bad);
    CHECK(!ok);
    dec("\\xZ1", false, &ok, &bad);
    CHECK(!ok);
    /* CRLF in source text is a plain newline, raw or not; a lone CR stays. */
    r = dec("a\r\nb", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "a\nb");
    r = dec("a\r\nb", true, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "a\nb");
    r = dec("a\rb\\r", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "a\rb\r");

    /* Escapes cut off at the end of the input. */
    dec("ab\\x4", false, &ok, &bad);
    CHECK(!ok); CHECK_INT(bad, 2);
    dec("a\\u{", false, &ok, &bad);
    CHECK(!ok); CHECK_INT(bad, 1);
    dec("a\\u{12", false, &ok, &bad);
    CHECK(!ok); CHECK_INT(bad, 1);
    dec("abc\\", false, &ok, &bad);
    CHECK(!ok); CHECK_INT(bad, 3);

    r = dec("\\u{10FFFF}", false, &ok, &bad);
    CHECK(ok); CHECK_STR(r, "\xF4\x8F\xBF\xBF");
}

UNIT_MAIN()
