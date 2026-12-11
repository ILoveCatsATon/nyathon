#include "unit.h"
#include "ustr.h"

#include <math.h>

static void run_tests(void) {
    const char *cafe = "caf\xC3\xA9\xF0\x9F\x90\xB1"; /* cafe + e-acute + cat emoji */
    bool ascii = true;
    CHECK_INT(utf8_count(cafe, strlen(cafe), &ascii), 5);
    CHECK(!ascii);
    CHECK_INT(utf8_count("abc", 3, &ascii), 3);
    CHECK(ascii);
    CHECK_INT(utf8_count("", 0, &ascii), 0);
    CHECK(ascii);
    /* invalid bytes: each counts as one code point, and is not ascii */
    CHECK_INT(utf8_count("\xC3", 1, &ascii), 1);
    CHECK(!ascii);
    CHECK_INT(utf8_count("a\xFF\xFE" "b", 4, &ascii), 4);
    CHECK_INT(utf8_count("\xE2\x82", 2, &ascii), 2);     /* truncated 3-byte */
    CHECK_INT(utf8_count("\xC0\x80", 2, &ascii), 2);     /* overlong */
    CHECK_INT(utf8_count("\xED\xA0\x80", 3, &ascii), 3); /* surrogate */

    size_t len = strlen(cafe);
    CHECK_INT(utf8_offset(cafe, len, false, 0), 0);
    CHECK_INT(utf8_offset(cafe, len, false, 3), 3);
    CHECK_INT(utf8_offset(cafe, len, false, 4), 5);
    CHECK_INT(utf8_offset(cafe, len, false, 5), 9);
    CHECK_INT(utf8_offset(cafe, len, false, 99), 9);
    CHECK_INT(utf8_offset("abcdef", 6, true, 4), 4);
    CHECK_INT(utf8_offset("abcdef", 6, true, 99), 6);

    char out[4];
    CHECK_INT(utf8_encode(0x41, out), 1);
    CHECK_INT((unsigned char)out[0], 0x41);
    CHECK_INT(utf8_encode(0xE9, out), 2);
    CHECK_INT((unsigned char)out[0], 0xC3);
    CHECK_INT((unsigned char)out[1], 0xA9);
    CHECK_INT(utf8_encode(0x20AC, out), 3);
    CHECK_INT((unsigned char)out[0], 0xE2);
    CHECK_INT((unsigned char)out[1], 0x82);
    CHECK_INT((unsigned char)out[2], 0xAC);
    CHECK_INT(utf8_encode(0x1F431, out), 4);
    CHECK_INT((unsigned char)out[0], 0xF0);
    CHECK_INT((unsigned char)out[1], 0x9F);
    CHECK_INT((unsigned char)out[2], 0x90);
    CHECK_INT((unsigned char)out[3], 0xB1);
    CHECK_INT(utf8_encode(0x110000, out), 0);
    CHECK_INT(utf8_encode(0xD800, out), 0);

    CHECK(utf8_valid(cafe, len));
    CHECK(utf8_valid("", 0));
    CHECK(!utf8_valid("\xC3", 1));
    CHECK(!utf8_valid("\xC0\x80", 2));
    CHECK(!utf8_valid("\xED\xA0\x80", 3));
    CHECK(!utf8_valid("\xF4\x90\x80\x80", 4));

    char buf[40];
    format_float_repr(0.1 + 0.2, buf, sizeof buf);
    CHECK_STR(buf, "0.30000000000000004");
    format_float_repr(3.0, buf, sizeof buf);
    CHECK_STR(buf, "3.0");
    format_float_repr(0.1, buf, sizeof buf);
    CHECK_STR(buf, "0.1");
    format_float_repr(1e100, buf, sizeof buf);
    CHECK_STR(buf, "1e+100");
    format_float_repr(-0.0, buf, sizeof buf);
    CHECK_STR(buf, "-0.0");
    format_float_repr(0.0, buf, sizeof buf);
    CHECK_STR(buf, "0.0");
    format_float_repr(-2.5, buf, sizeof buf);
    CHECK_STR(buf, "-2.5");
    volatile double zero = 0.0;
    format_float_repr(1.0 / zero, buf, sizeof buf);
    CHECK_STR(buf, "inf");
    format_float_repr(-1.0 / zero, buf, sizeof buf);
    CHECK_STR(buf, "-inf");
    format_float_repr(zero / zero, buf, sizeof buf);
    CHECK_STR(buf, "nan");
    format_float_repr(1e22, buf, sizeof buf);
    CHECK_STR(buf, "1e+22");
    char tiny[4];
    format_float_repr(1234567.5, tiny, sizeof tiny);
    CHECK_INT(strlen(tiny), 3); /* truncated but NUL-terminated */
}

UNIT_MAIN()
