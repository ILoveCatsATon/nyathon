#include "unit.h"
#include "lexer.h"

typedef struct { const char *src; bool incomplete, colon; } Case;

static void test_cases(void) {
    static const Case cases[] = {
        {"x = 1\n", false, false},
        {"think f():\n", false, true},
        {"d = {\"a\":\n", true, false},
        {"s = \"x:\"\n", false, false},
        {"x = 1  # note:\n", false, false},
        {"xs[1:\n", true, false},
        {"t = \"\"\"abc\n", true, false},
        {"t = \"\"\"abc\"\"\"\n", false, false},
        {"if a:\n    b\n", false, false},
        {"s = \"open\n", false, false},
        {"think f():  # why\n", false, true},
        {"think f():\n\n", false, true},
        {"f(1,\n", true, false},
        {"f(1,\n  2)\n", false, false},
        {"x = (1 +\n", true, false},
        {"x = ')'\n", false, false},
        {"t = '''a\nb'''\n", false, false},
        {"s = \"a {x\n", false, false},
        {"x = 1 +\\\n", false, false},
        {"cat g = kitten(): \"hi\"\n", false, false},
        {"if awake: 'yes'\n", false, false},
        {"x = r\"a\":\n", false, true},
        {"#= open\n", true, false},
        {"x = 1 #= a\nb\n", true, false},
        {"#= a =#\n", false, false},
        {"#= a #= b =#\n", true, false},
        {"#= a #= b =# c =#\nx:\n", false, true},
        {"", false, false},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        LexInput r = lex_input_check(cases[i].src, strlen(cases[i].src));
        if (r.incomplete != cases[i].incomplete || r.last_line_colon != cases[i].colon)
            printf("  case %zu [%s]: got {%d,%d}\n", i, cases[i].src, r.incomplete, r.last_line_colon);
        CHECK(r.incomplete == cases[i].incomplete);
        CHECK(r.last_line_colon == cases[i].colon);
    }
}

/* P6: an input whose first token is `@` or starts a block statement stays open until a blank line. */
static void test_needs_block(void) {
    static const struct { const char *src; bool needs; } cases[] = {
        {"@loud\n", true},
        {"if x: purr(1)\n", true},
        {"unless x: purr(1)\n", true},
        {"while x: x -= 1\n", true},
        {"until x: x += 1\n", true},
        {"for i in xs: purr(i)\n", true},
        {"repeat 3: purr(1)\n", true},
        {"investigate: purr(1)\n", true},
        {"with f() as g: purr(1)\n", true},
        {"think f() => 1\n", true},
        {"clan A: nap\n", true},
        {"breed B:\n", true},
        {"# note\n@loud\n", true},
        {"x = 1\n", false},
        {"purr(1)\n", false},
        {"cat y = 2\n", false},
        {"", false},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        LexInput r = lex_input_check(cases[i].src, strlen(cases[i].src));
        if (r.needs_block != cases[i].needs) printf("  needs_block case %zu [%s]\n", i, cases[i].src);
        CHECK(r.needs_block == cases[i].needs);
    }
}

static void run_tests(void) {
    test_cases();
    test_needs_block();
}

UNIT_MAIN()
