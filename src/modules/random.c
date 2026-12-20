/* Built-in module `random`. xoshiro256** seeded from OS entropy the
 * first time the module is adopted; `seed(n)` makes it repeatable. NOT cryptographically secure. */
#include <math.h>
#include <string.h>

#include "buf.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "rng.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* ValueError `<fq>() needs <what>, got <repr>.`; always false. */
static bool needs_error(Interp *I, const char *fq, const char *what, Value v) {
    Buf b;
    buf_init(&b);
    if (value_repr(I, v, &b)) {
        buf_append(&b, "", 1);
        nya_raise(I, ERR_VALUE, "%s() needs %s, got %s.", fq, what, b.data);
    }
    buf_free(&b);
    return false;
}

/* A list, tuple, str or range as a sequence for seq_length/seq_at. */
static bool arg_seq(Interp *I, const char *fq, Value v, int64_t *len) {
    *len = seq_length(v);
    if (*len < 0)
        return nya_raise(I, ERR_TYPE,
                         "%s() argument 'xs' must be a list, tuple, str or range, got %s.", fq,
                         value_type_name(v));
    return true;
}

FN(r_seed) {
    BIND("random.seed", 1, "n");
    int64_t n;
    if (!arg_int(I, "random.seed", "n", a[0], &n)) return false;
    rng_seed(&I->rng, (uint64_t)n);
    I->rng_seeded = true;
    *out = V_VOID;
    return true;
}

FN(r_random) {
    BIND0("random.random");
    *out = V_FLOAT(rng_double(&I->rng));
    return true;
}

FN(r_uniform) {
    BIND("random.uniform", 2, "a", "b");
    double x, y;
    if (!arg_num(I, "random.uniform", "a", a[0], &x) || !arg_num(I, "random.uniform", "b", a[1], &y))
        return false;
    *out = V_FLOAT(x + (y - x) * rng_double(&I->rng));
    return true;
}

FN(r_randint) {
    BIND("random.randint", 2, "a", "b");
    int64_t lo, hi;
    if (!arg_int(I, "random.randint", "a", a[0], &lo) || !arg_int(I, "random.randint", "b", a[1], &hi))
        return false;
    if (lo > hi)
        return nya_raise(I, ERR_VALUE, "random.randint() needs a <= b, got a %lld and b %lld.",
                         (long long)lo, (long long)hi);
    uint64_t span = (uint64_t)hi - (uint64_t)lo + 1; /* 0 = the whole int64 range */
    uint64_t off = span == 0 ? rng_next(&I->rng) : rng_below(&I->rng, span);
    *out = V_INT((int64_t)((uint64_t)lo + off));
    return true;
}

FN(r_coin) {
    BIND0("random.coin");
    *out = V_BOOL((rng_next(&I->rng) >> 63) != 0);
    return true;
}

FN(r_choice) {
    BIND("random.choice", 1, "xs");
    int64_t n;
    if (!arg_seq(I, "random.choice", a[0], &n)) return false;
    if (n == 0)
        return nya_raise(I, ERR_INDEX, "random.choice() needs a non-empty list, tuple, str or range.");
    return seq_at(I, a[0], (int64_t)rng_below(&I->rng, (uint64_t)n), out);
}

FN(r_choices) {
    BIND("random.choices", 2, "xs", "k");
    int64_t n, k;
    if (!arg_seq(I, "random.choices", a[0], &n) || !arg_int(I, "random.choices", "k", a[1], &k))
        return false;
    if (k < 0) return needs_error(I, "random.choices", "k >= 0", a[1]);
    if (!check_size(I, (size_t)k)) return false; /* the same cap as `*` repetition */
    if (n == 0 && k > 0)
        return nya_raise(I, ERR_INDEX, "random.choices() needs a non-empty list, tuple, str or range.");
    ObjList *l = list_new(I, k < 1024 ? (int)k : 1024);
    ROOT(I, V_OBJ(l));
    for (int64_t i = 0; i < k; i++) {
        Value v;
        if (!seq_at(I, a[0], (int64_t)rng_below(&I->rng, (uint64_t)n), &v)) {
            UNROOT(I, 1);
            return false;
        }
        list_push(I, l, v);
    }
    UNROOT(I, 1);
    *out = V_OBJ(l);
    return true;
}

/* Sparse position map for random.sample: key i -> position (absent = i itself). Open
 * addressing with capacity >= 4(k+1), so it is never more than a quarter full and never grows. */
typedef struct {
    int64_t *keys, *vals;
    size_t mask;
} SwapMap;

static bool swap_init(SwapMap *m, int64_t k) {
    size_t cap = 16;
    while (cap < (size_t)k * 4 + 4) cap *= 2; /* k <= 2^30 (check_size): no overflow */
    m->keys = malloc(cap * sizeof *m->keys);
    m->vals = malloc(cap * sizeof *m->vals);
    m->mask = cap - 1;
    if (!m->keys || !m->vals) {
        free(m->keys);
        free(m->vals);
        return false;
    }
    for (size_t i = 0; i < cap; i++) m->keys[i] = -1;
    return true;
}

static size_t swap_slot(const SwapMap *m, int64_t key) {
    size_t h = (size_t)(((uint64_t)key * 0x9E3779B97F4A7C15ull) >> 20) & m->mask;
    while (m->keys[h] != -1 && m->keys[h] != key) h = (h + 1) & m->mask;
    return h;
}

static int64_t swap_get(const SwapMap *m, int64_t key) {
    size_t h = swap_slot(m, key);
    return m->keys[h] == key ? m->vals[h] : key;
}

static void swap_put(SwapMap *m, int64_t key, int64_t val) {
    size_t h = swap_slot(m, key);
    m->keys[h] = key;
    m->vals[h] = val;
}

static void swap_free(SwapMap *m) {
    free(m->keys);
    free(m->vals);
}

FN(r_sample) {
    BIND("random.sample", 2, "xs", "k");
    int64_t n, k;
    if (!arg_seq(I, "random.sample", a[0], &n) || !arg_int(I, "random.sample", "k", a[1], &k))
        return false;
    if (k < 0) return needs_error(I, "random.sample", "k >= 0", a[1]);
    if (k > n)
        return nya_raise(I, ERR_VALUE, "random.sample() can't take %lld items from %lld.",
                         (long long)k, (long long)n);
    if (!check_size(I, (size_t)k)) return false; /* the same cap as `*` repetition */
    /* Partial Fisher-Yates over the positions 0..n-1, k steps. Only the positions a swap
     * touched are stored (a sparse map, at most k entries), so memory is O(k) even for a
     * huge range; the draws and the result are the same as with a full position array. */
    SwapMap sm;
    if (!swap_init(&sm, k)) return nya_raise(I, ERR_ERROR, "Out of memory in random.sample().");
    ObjList *l = list_new(I, k < 1024 ? (int)k : 1024);
    ROOT(I, V_OBJ(l));
    for (int64_t i = 0; i < k; i++) {
        int64_t j = i + (int64_t)rng_below(&I->rng, (uint64_t)(n - i));
        int64_t pi = swap_get(&sm, i), pj = swap_get(&sm, j);
        swap_put(&sm, j, pi); /* pos[i] = pos[j] is never read again, so it isn't stored */
        Value v;
        if (!seq_at(I, a[0], pj, &v)) {
            UNROOT(I, 1);
            swap_free(&sm);
            return false;
        }
        list_push(I, l, v);
    }
    UNROOT(I, 1);
    swap_free(&sm);
    *out = V_OBJ(l);
    return true;
}

FN(r_shuffle) {
    BIND("random.shuffle", 1, "xs");
    ObjList *l;
    if (!arg_list(I, "random.shuffle", "xs", a[0], &l)) return false;
    for (int i = l->count - 1; i > 0; i--) {
        int j = (int)rng_below(&I->rng, (uint64_t)i + 1);
        Value t = l->items[i];
        l->items[i] = l->items[j];
        l->items[j] = t;
    }
    *out = V_VOID;
    return true;
}

FN(r_gauss) {
    BIND("random.gauss", 2, "mu", "sigma");
    double mu, sigma;
    if (!arg_num(I, "random.gauss", "mu", a[0], &mu) ||
        !arg_num(I, "random.gauss", "sigma", a[1], &sigma))
        return false;
    if (sigma < 0) return needs_error(I, "random.gauss", "sigma >= 0", a[1]);
    /* Box-Muller, no cached second value; 1 - u keeps the log argument above 0. */
    double u1 = 1.0 - rng_double(&I->rng), u2 = rng_double(&I->rng);
    *out = V_FLOAT(mu + sigma * sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2));
    return true;
}

bool mod_random_init(Interp *I, ObjModule *m) {
    if (!I->rng_seeded) {
        uint64_t seed;
#ifdef NYA_FUZZ
        seed = 0x6e79617468306e21ULL; /* fixed: both engines, and a second run, draw the same numbers */
#else
        if (!plat_entropy(&seed, sizeof seed))
            return nya_raise(I, ERR_ERROR, "Couldn't get random numbers from the system.");
#endif
        rng_seed(&I->rng, seed);
        I->rng_seeded = true;
    }
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"seed", "random.seed", r_seed}, {"random", "random.random", r_random},
        {"uniform", "random.uniform", r_uniform}, {"randint", "random.randint", r_randint},
        {"choice", "random.choice", r_choice}, {"choices", "random.choices", r_choices},
        {"sample", "random.sample", r_sample}, {"shuffle", "random.shuffle", r_shuffle},
        {"gauss", "random.gauss", r_gauss}, {"coin", "random.coin", r_coin},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    return true;
}
