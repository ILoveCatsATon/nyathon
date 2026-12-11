/* Tiny unit-test helpers. Each tests/unit/test_*.c is its own program. */
#ifndef NYA_UNIT_H
#define NYA_UNIT_H

#include <stdio.h>
#include <string.h>

/* Time limits in the unit tests are set for normal builds. Sanitizer builds (make SAN=1) run several times
   slower, and on a slow CI machine a 0.5 s limit fails, so the limits there are 10 times looser. They still
   catch the runaway (exponential) cases they are for. */
#if defined(__SANITIZE_ADDRESS__)
#define UNIT_TIME_SCALE 10.0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define UNIT_TIME_SCALE 10.0
#endif
#endif
#ifndef UNIT_TIME_SCALE
#define UNIT_TIME_SCALE 1.0
#endif

static int unit_checks = 0;
static int unit_failed = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        unit_checks++;                                                       \
        if (!(cond)) {                                                       \
            unit_failed++;                                                   \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                    \
    } while (0)

#define CHECK_INT(a, b)                                                      \
    do {                                                                     \
        long long unit_a = (long long)(a), unit_b = (long long)(b);          \
        unit_checks++;                                                       \
        if (unit_a != unit_b) {                                              \
            unit_failed++;                                                   \
            printf("  FAIL %s:%d: %s == %s (got %lld, expected %lld)\n",     \
                   __FILE__, __LINE__, #a, #b, unit_a, unit_b);              \
        }                                                                    \
    } while (0)

#define CHECK_STR(a, b)                                                      \
    do {                                                                     \
        const char *unit_sa = (a), *unit_sb = (b);                           \
        unit_checks++;                                                       \
        if (unit_sa == NULL || unit_sb == NULL                               \
                ? unit_sa != unit_sb                                         \
                : strcmp(unit_sa, unit_sb) != 0) {                           \
            unit_failed++;                                                   \
            printf("  FAIL %s:%d: %s == %s (got \"%s\", expected \"%s\")\n", \
                   __FILE__, __LINE__, #a, #b,                               \
                   unit_sa ? unit_sa : "(null)",                             \
                   unit_sb ? unit_sb : "(null)");                            \
        }                                                                    \
    } while (0)

/* Define `static void run_tests(void)` before using this. */
#define UNIT_MAIN()                                                          \
    int main(void) {                                                         \
        run_tests();                                                         \
        printf("unit %s: %d checks, %d failed\n", __FILE__, unit_checks,     \
               unit_failed);                                                 \
        return unit_failed ? 1 : 0;                                          \
    }

#endif
