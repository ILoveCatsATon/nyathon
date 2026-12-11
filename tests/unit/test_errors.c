/* Error instances, traceback snapshots, uncaught printing and format specs. */
#include "unit.h"

#include <stdlib.h>

#include "ast.h"
#include "buf.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "object.h"
#include "types.h"
#include "ustr.h"

static void fresh(Interp *I, bool stress) {
    interp_init(I);
    I->gc_stress = stress;
    types_init(I);
}

static char *capture(Interp *I) {
    FILE *f = tmpfile();
    nya_print_uncaught(I, f);
    long n = ftell(f);
    rewind(f);
    char *s = malloc((size_t)n + 1);
    size_t got = fread(s, 1, (size_t)n, f);
    s[got] = '\0';
    fclose(f);
    return s;
}

static void test_instance_and_traceback(bool stress) {
    Interp I;
    fresh(&I, stress);
    const char *src = "line one\ncat x = nam\n";
    I.cur_src = src;
    I.cur_src_len = strlen(src);
    I.cur_file = I.main_file = "t.nya";
    Node n = {0};
    n.kind = N_NAME;
    n.line = 2;
    n.col = 9;
    n.span = 3;
    I.cur_node = &n;
    CHECK(!nya_raise(&I, ERR_NAME, "Undefined variable '%s'.", "nam"));
    nya_hint(&I, "Did you mean '%s'?", "name");
    CHECK(I.has_error && I.error_kind == ERR_NAME);
    CHECK(IS_INSTANCE(I.error));
    CHECK(AS_INSTANCE(I.error)->clan == I.error_clans[ERR_NAME]);
    CHECK(AS_INSTANCE(I.error)->clan->parent == I.error_clans[ERR_ERROR]);
    CHECK_STR(nya_error_message(&I), "Undefined variable 'nam'.");
    char *out = capture(&I);
    CHECK(strstr(out, "HISS! NameError: Undefined variable 'nam'.\n  Did you mean 'name'?\n") == out);
    CHECK(strstr(out, "  File: t.nya\n  Line: 2\n  Column: 9\n") != NULL);
    CHECK(strstr(out, "    2 | cat x = nam\n") != NULL);
    CHECK(strstr(out, "^^^\n") != NULL);
    CHECK(strstr(out, "  Traceback (most recent call last):\n    t.nya:2  in <main>\n") != NULL);
    free(out);

    /* two frames: main calls f() at line 20, f calls g() at line 5, error at line 7 */
    I.frames = malloc(2 * sizeof(CallFrame));
    I.frames_cap = 2;
    I.nframes = 2;
    I.frames[0] = (CallFrame){"f", "t.nya", 20, 1};
    I.frames[1] = (CallFrame){"g", "t.nya", 5, 1};
    n.line = 7;
    I.cur_node = &n;
    nya_raise(&I, ERR_ZERO_DIV, "Division by zero.");
    out = capture(&I);
    const char *a = strstr(out, "t.nya:20  in <main>\n");
    const char *b = strstr(out, "t.nya:5  in f()\n");
    const char *c = strstr(out, "t.nya:7  in g()\n");
    CHECK(a && b && c && a < b && b < c);
    CHECK(strstr(out, "HISS! ZeroDivisionError: Division by zero.\n") == out);
    free(out);
    I.nframes = 0;
    interp_free(&I);
    CHECK_INT(I.total_allocs, I.total_frees);
}

static void test_bare_interp(void) {
    Interp I;
    interp_init(&I);
    nya_raise(&I, ERR_TYPE, "bad %d", 1); /* no clans yet: plain message str */
    CHECK(IS_STR(I.error));
    CHECK_STR(nya_error_message(&I), "bad 1");
    interp_free(&I);
}

static char *fmt(Interp *I, Value v, const char *spec) {
    Buf b;
    buf_init(&b);
    bool ok = format_spec(I, v, spec, (int)strlen(spec), &b);
    char *s = NULL;
    if (ok) {
        s = malloc(b.len + 1);
        memcpy(s, b.data ? b.data : "", b.len);
        s[b.len] = '\0';
    }
    buf_free(&b);
    return s;
}

static void expect_fmt(Interp *I, Value v, const char *spec, const char *want) {
    char *s = fmt(I, v, spec);
    if (!s) {
        unit_checks++;
        unit_failed++;
        printf("  FAIL format spec '%s' raised: %s\n", spec, nya_error_message(I));
        I->has_error = false;
        return;
    }
    CHECK_STR(s, want);
    free(s);
}

static void expect_bad(Interp *I, Value v, const char *spec, const char *msg) {
    char *s = fmt(I, v, spec);
    CHECK(s == NULL);
    CHECK(I->has_error && I->error_kind == ERR_VALUE);
    CHECK_STR(nya_error_message(I), msg);
    I->has_error = false;
    free(s);
}

static void test_format_spec(bool stress) {
    Interp I;
    fresh(&I, stress);
    ObjStr *hi = str_intern(&I, "hi", 2);
    ObjStr *cafe = str_intern(&I, "caf\xC3\xA9", 5);
    expect_fmt(&I, V_INT(42), ">5", "   42");
    expect_fmt(&I, V_INT(42), "<5", "42   ");
    expect_fmt(&I, V_INT(42), "^6", "  42  ");
    expect_fmt(&I, V_INT(42), "*^7", "**42***");
    expect_fmt(&I, V_INT(-42), "06", "-00042");
    expect_fmt(&I, V_INT(255), "x", "ff");
    expect_fmt(&I, V_INT(-255), "b", "-11111111");
    expect_fmt(&I, V_INT(INT64_MIN), "d", "-9223372036854775808");
    expect_fmt(&I, V_INT(1234567), ",", "1,234,567");
    expect_fmt(&I, V_INT(3), "+d", "+3");
    expect_fmt(&I, V_INT(3), " d", " 3");
    expect_fmt(&I, V_INT(3), ".2f", "3.00");
    expect_fmt(&I, V_FLOAT(3.14159), ".2f", "3.14");
    expect_fmt(&I, V_FLOAT(0.5), "%", "50.000000%");
    expect_fmt(&I, V_FLOAT(0.256), ".1%", "25.6%");
    expect_fmt(&I, V_FLOAT(1234.5), ",.1f", "1,234.5");
    expect_fmt(&I, V_FLOAT(0.000123), "e", "1.230000e-04");
    expect_fmt(&I, V_FLOAT(2.5), "", "2.5");
    expect_fmt(&I, V_FLOAT(-1.5), "08.2f", "-0001.50");
    expect_fmt(&I, V_OBJ(hi), "^6", "  hi  ");
    expect_fmt(&I, V_OBJ(hi), ">5", "   hi");
    expect_fmt(&I, V_OBJ(hi), "-<5", "hi---");
    expect_fmt(&I, V_OBJ(cafe), ".3", "caf");
    expect_fmt(&I, V_OBJ(cafe), ">6", "  caf\xC3\xA9");
    expect_fmt(&I, V_OBJ(cafe), "\xC3\xA9^6", "\xC3\xA9" "caf" "\xC3\xA9\xC3\xA9");
    expect_fmt(&I, V_BOOL(true), ">7", "  awake");
    expect_fmt(&I, V_VOID, "", "void");
    expect_fmt(&I, V_INT(7), "", "7");
    expect_bad(&I, V_INT(1), "x.2", "Bad format spec 'x.2' for int.");
    expect_bad(&I, V_OBJ(hi), "d", "Bad format spec 'd' for str.");
    expect_bad(&I, V_FLOAT(1.0), "d", "Bad format spec 'd' for float.");
    expect_bad(&I, V_INT(1), "q", "Bad format spec 'q' for int.");
    expect_bad(&I, V_INT(1), "5.", "Bad format spec '5.' for int.");
    expect_bad(&I, V_BOOL(true), "d", "Bad format spec 'd' for bool.");
    expect_bad(&I, V_INT(1), "99999999999", "Bad format spec '99999999999' for int.");
    interp_free(&I);
    CHECK_INT(I.total_allocs, I.total_frees);
}

static void run_tests(void) {
    test_instance_and_traceback(false);
    test_instance_and_traceback(true);
    test_bare_interp();
    test_format_spec(false);
    test_format_spec(true);
}

UNIT_MAIN()
