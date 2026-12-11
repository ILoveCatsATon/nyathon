#include "unit.h"

#include "platform.h"

static int g_counter;
static PlatCoro *g_self;

static void ping_entry(void *arg) {
    (void)arg;
    for (int i = 0; i < 1000; i++) {
        g_counter++;
        plat_coro_yield(g_self);
    }
}

static void test_ping_pong(void) {
    g_counter = 0;
    PlatCoro *c = plat_coro_new(ping_entry, NULL, PLAT_CORO_RESERVE);
    CHECK(c != NULL);
    if (!c) return;
    g_self = c;
    CHECK(plat_coro_live() == 1);
    int resumes = 0;
    while (!plat_coro_finished(c)) {
        plat_coro_resume(c);
        resumes++;
    }
    CHECK_INT(g_counter, 1000);
    CHECK_INT(resumes, 1001);
    plat_coro_free(c);
    CHECK_INT(plat_coro_live(), 0);
}

static char g_log[16];
static int g_loglen;
static PlatCoro *g_a, *g_b;

static void b_entry(void *arg) {
    (void)arg;
    for (int i = 0; i < 3; i++) {
        g_log[g_loglen++] = 'b';
        plat_coro_yield(g_b);
    }
}

static void a_entry(void *arg) {
    (void)arg;
    for (int i = 0; i < 3; i++) {
        plat_coro_resume(g_b);
        g_log[g_loglen++] = 'a';
        plat_coro_yield(g_a);
    }
}

static void test_nested(void) {
    g_loglen = 0;
    g_a = plat_coro_new(a_entry, NULL, PLAT_CORO_RESERVE);
    g_b = plat_coro_new(b_entry, NULL, PLAT_CORO_RESERVE);
    CHECK(g_a && g_b);
    if (!g_a || !g_b) return;
    while (!plat_coro_finished(g_a)) plat_coro_resume(g_a);
    g_log[g_loglen] = 0;
    CHECK_STR(g_log, "bababa");
    CHECK(!plat_coro_finished(g_b));
    plat_coro_free(g_a);
    plat_coro_free(g_b);
    CHECK_INT(plat_coro_live(), 0);
}

static int deep(int n) {
    volatile char pad[1024];
    pad[0] = (char)n;
    pad[1023] = 1;
    if (n == 0) return 0;
    int r = deep(n - 1) + 1;
    return r + (pad[1023] - 1);
}

static int g_deep_result;

static void deep_entry(void *arg) {
    (void)arg;
    g_deep_result = deep(600); /* ~600 KB of the 1 MB reserve */
}

static void test_deep(void) {
    PlatCoro *c = plat_coro_new(deep_entry, NULL, PLAT_CORO_RESERVE);
    CHECK(c != NULL);
    if (!c) return;
    plat_coro_resume(c);
    CHECK(plat_coro_finished(c));
    CHECK_INT(g_deep_result, 600);
    plat_coro_free(c);
    CHECK_INT(plat_coro_live(), 0);
}

static uintptr_t g_gbase;
static size_t g_glimit;
static bool g_gok_inside, g_in_range;

static void guard_entry(void *arg) {
    (void)arg;
    char here;
    g_gok_inside = plat_coro_stack_guard(g_self, &g_gbase, &g_glimit);
    uintptr_t a = PLAT_STACK_HERE(here);
    /* A Windows fiber can start up to ~2.2 KB below the true stack top (stack randomization),
     * sometimes above g_gbase (= top - 256). Production stack_low saturates, so only this test
     * needs the slack: accept up to 256 bytes above base. */
    g_in_range = g_gok_inside && a < g_gbase + 256 && (a > g_gbase || g_gbase - a < g_glimit);
}

static void test_guard(void) {
    uintptr_t b;
    size_t l;
    PlatCoro *c = plat_coro_new(guard_entry, NULL, PLAT_CORO_RESERVE);
    CHECK(c != NULL);
    if (!c) return;
    g_self = c;
    CHECK(!plat_coro_stack_guard(c, &b, &l)); /* not started yet */
    plat_coro_resume(c);
    CHECK(g_gok_inside);
    CHECK(g_in_range);
    CHECK(g_glimit > 512 * 1024 && g_glimit < PLAT_CORO_RESERVE);
    CHECK(plat_coro_stack_guard(c, &b, &l) && b == g_gbase && l == g_glimit);
    plat_coro_free(c);
    CHECK_INT(plat_coro_live(), 0);
}

static void quick_entry(void *arg) { g_counter += (int)(intptr_t)arg; }
static void once_entry(void *arg) {
    (void)arg;
    g_counter++;
    plat_coro_yield(g_self);
    g_counter += 1000;
}

static void test_churn(void) {
    g_counter = 0;
    for (int i = 0; i < 10000; i++) {
        PlatCoro *c = plat_coro_new(quick_entry, (void *)(intptr_t)1, PLAT_CORO_RESERVE);
        if (!c) { CHECK(c != NULL); return; }
        plat_coro_resume(c);
        if (!plat_coro_finished(c)) { CHECK(0); }
        plat_coro_free(c);
    }
    CHECK_INT(g_counter, 10000);
    g_counter = 0;
    for (int i = 0; i < 1000; i++) {
        PlatCoro *c = plat_coro_new(once_entry, NULL, PLAT_CORO_RESERVE);
        if (!c) { CHECK(c != NULL); return; }
        g_self = c;
        plat_coro_resume(c);
        plat_coro_free(c); /* suspended */
    }
    CHECK_INT(g_counter, 1000);
    for (int i = 0; i < 100; i++) {
        PlatCoro *c = plat_coro_new(quick_entry, NULL, PLAT_CORO_RESERVE);
        CHECK(c != NULL);
        plat_coro_free(c);
    }
    CHECK_INT(plat_coro_live(), 0);
}

static void run_tests(void) {
    test_ping_pong();
    test_nested();
    test_deep();
    test_guard();
    test_churn();
}

UNIT_MAIN()
