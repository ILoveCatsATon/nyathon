#include "unit.h"

#include <stdbool.h>

#include "rng.h"

static void run_tests(void) {
    Rng r = {{1, 2, 3, 4}};
    CHECK(rng_next(&r) == 11520ULL);
    CHECK(rng_next(&r) == 0ULL);
    rng_seed(&r, 0);
    CHECK(r.s[0] == 0xe220a8397b1dcdafULL);
    CHECK(rng_below(&r, 1) == 0);
    int counts[6] = {0};
    bool in_range = true;
    for (int i = 0; i < 100000; i++) {
        uint64_t v = rng_below(&r, 6);
        if (v > 5) in_range = false;
        else counts[v]++;
    }
    CHECK(in_range);
    for (int i = 0; i < 6; i++) CHECK(counts[i] >= 15000 && counts[i] <= 18400);
    bool dbl_ok = true;
    for (int i = 0; i < 10000; i++) {
        double d = rng_double(&r);
        if (!(d >= 0.0 && d < 1.0)) dbl_ok = false;
    }
    CHECK(dbl_ok);
}

UNIT_MAIN()
