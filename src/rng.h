/* xoshiro256** generator. Not cryptographically secure. */
#ifndef NYA_RNG_H
#define NYA_RNG_H

#include <stdint.h>

typedef struct Rng {
    uint64_t s[4];
} Rng;

void rng_seed(Rng *r, uint64_t seed);   /* s[0..3] = four successive splitmix64 outputs */
uint64_t rng_next(Rng *r);              /* xoshiro256** */
double rng_double(Rng *r);              /* (next >> 11) * 2^-53, in [0, 1) */
uint64_t rng_below(Rng *r, uint64_t n); /* unbiased in [0, n), n > 0 (rejection) */

#endif
