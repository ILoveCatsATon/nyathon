/* Built-in module `statistics`. `xs` is any iterable (collect_items makes
 * a private rooted copy). mean/median/variance/stdev take ints and floats only (never bool) and
 * give floats; mode/multimode need hashable values; min/max take any values with the usual
 * ordering. mean uses Neumaier summation, variance is two-pass (mean first). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "table.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

static bool items_of(Interp *I, Value xs, ObjList **out) {
    return collect_items(I, xs, I->cur_node, out);
}

static bool no_values(Interp *I, const char *fq) {
    return nya_raise(I, ERR_STATISTICS, "%s() needs at least one value.", fq);
}

/* Turns the items into a malloc'd double array (caller frees); TypeError for a non-number. */
static bool to_doubles(Interp *I, const char *fq, ObjList *items, double **out) {
    int n = items->count;
    double *d = malloc((size_t)(n > 0 ? n : 1) * sizeof *d);
    if (!d) buf_oom();
    for (int i = 0; i < n; i++) {
        Value v = items->items[i];
        if (IS_INT(v)) {
            d[i] = (double)v.as.i;
        } else if (IS_FLOAT(v)) {
            d[i] = v.as.f;
        } else {
            Buf b;
            buf_init(&b);
            if (value_brief(I, v, &b)) {
                buf_append(&b, "", 1);
                nya_raise(I, ERR_TYPE, "%s() needs numbers, got %s.", fq, b.data);
            }
            buf_free(&b);
            free(d);
            return false;
        }
    }
    *out = d;
    return true;
}

static double neumaier(const double *d, int n) {
    double sum = 0, c = 0;
    for (int i = 0; i < n; i++) {
        double t = sum + d[i];
        if (fabs(sum) >= fabs(d[i])) c += (sum - t) + d[i];
        else c += (d[i] - t) + sum;
        sum = t;
    }
    if (!isfinite(sum)) return sum; /* inf/nan inputs: the compensation would be nan */
    return sum + c;
}

/* Collects `xs`, requires >= min_n items, converts to doubles. On success the list is rooted
 * (caller UNROOTs 1) and *d is malloc'd. `short_msg` (may be NULL) replaces "needs at least one
 * value." when there are too few. */
static bool numbers(Interp *I, const char *fq, Value xs, int min_n, const char *short_msg,
                    ObjList **items, double **d) {
    if (!items_of(I, xs, items)) return false;
    ROOT(I, V_OBJ(*items));
    if ((*items)->count < min_n) {
        UNROOT(I, 1);
        if (short_msg) return nya_raise(I, ERR_STATISTICS, "%s() %s", fq, short_msg);
        return no_values(I, fq);
    }
    if (!to_doubles(I, fq, *items, d)) {
        UNROOT(I, 1);
        return false;
    }
    return true;
}

FN(s_mean) {
    BIND("statistics.mean", 1, "xs");
    ObjList *items;
    double *d;
    if (!numbers(I, "statistics.mean", a[0], 1, NULL, &items, &d)) return false;
    *out = V_FLOAT(neumaier(d, items->count) / items->count);
    free(d);
    UNROOT(I, 1);
    return true;
}

static int cmp_double(const void *pa, const void *pb) {
    double x = *(const double *)pa, y = *(const double *)pb;
    if (isnan(x) || isnan(y)) return isnan(x) - isnan(y); /* nan sorts last */
    return (x > y) - (x < y);
}

FN(s_median) {
    BIND("statistics.median", 1, "xs");
    ObjList *items;
    double *d;
    if (!numbers(I, "statistics.median", a[0], 1, NULL, &items, &d)) return false;
    int n = items->count;
    qsort(d, (size_t)n, sizeof *d, cmp_double);
    *out = V_FLOAT(n % 2 ? d[n / 2] : (d[n / 2 - 1] + d[n / 2]) / 2.0);
    free(d);
    UNROOT(I, 1);
    return true;
}

/* mode (one = true: the first most common value) and multimode (all of them, first-seen order). */
static bool modes(Interp *I, const char *fq, Value xs, bool one, Value *out) {
    ObjList *items;
    if (!items_of(I, xs, &items)) return false;
    if (one && items->count == 0) return no_values(I, fq);
    ROOT(I, V_OBJ(items));
    ObjDict *counts = dict_new(I);
    ROOT(I, V_OBJ(counts));
    ObjList *res = list_new(I, 0);
    ROOT(I, V_OBJ(res));
    bool ok = true;
    for (int i = 0; i < items->count && ok; i++) {
        Value item = items->items[i], cur = V_VOID;
        bool found;
        if (!(ok = table_get(I, &counts->t, item, &cur, &found))) break;
        ok = table_set(I, &counts->t, item, V_INT(found ? cur.as.i + 1 : 1));
    }
    if (ok) { /* counting is over: no user code runs while the entries are walked */
        int64_t best = 0;
        for (int i = 0; i < counts->t.count; i++)
            if (!counts->t.entries[i].deleted && counts->t.entries[i].value.as.i > best)
                best = counts->t.entries[i].value.as.i;
        for (int i = 0; i < counts->t.count; i++) {
            struct Entry *e = &counts->t.entries[i];
            if (e->deleted || e->value.as.i != best) continue;
            list_push(I, res, e->key);
            if (one) break;
        }
        *out = one ? res->items[0] : V_OBJ(res);
    }
    UNROOT(I, 3);
    return ok;
}

FN(s_mode) {
    BIND("statistics.mode", 1, "xs");
    return modes(I, "statistics.mode", a[0], true, out);
}

FN(s_multimode) {
    BIND("statistics.multimode", 1, "xs");
    return modes(I, "statistics.multimode", a[0], false, out);
}

static bool extreme(Interp *I, const char *fq, Value xs, bool want_max, Value *out) {
    ObjList *items;
    if (!items_of(I, xs, &items)) return false;
    if (items->count == 0) return no_values(I, fq);
    ROOT(I, V_OBJ(items));
    Value best = items->items[0];
    bool ok = true;
    for (int i = 1; i < items->count && ok; i++) {
        Value v = items->items[i];
        bool less;
        ok = want_max ? value_less(I, best, v, &less) : value_less(I, v, best, &less);
        if (ok && less) best = v;
    }
    UNROOT(I, 1);
    if (ok) *out = best;
    return ok;
}

FN(s_min) {
    BIND("statistics.min", 1, "xs");
    return extreme(I, "statistics.min", a[0], false, out);
}

FN(s_max) {
    BIND("statistics.max", 1, "xs");
    return extreme(I, "statistics.max", a[0], true, out);
}

/* Shared by variance and stdev: two-pass, divisor n - 1 or n. */
static bool spread(Interp *I, const char *fq, Value xs, Value pop, bool root, Value *out) {
    bool population = false;
    if (!IS_UNDEF(pop) && !arg_bool(I, fq, "population", pop, &population)) return false;
    ObjList *items;
    double *d;
    if (!numbers(I, fq, xs, population ? 1 : 2,
                 population ? NULL : "needs at least two values (or population=awake).", &items,
                 &d))
        return false;
    int n = items->count;
    double m = neumaier(d, n) / n;
    for (int i = 0; i < n; i++) d[i] = (d[i] - m) * (d[i] - m);
    double v = neumaier(d, n) / (population ? n : n - 1);
    *out = V_FLOAT(root ? sqrt(v) : v);
    free(d);
    UNROOT(I, 1);
    return true;
}

FN(s_variance) {
    BIND("statistics.variance", 1, "xs", "population");
    return spread(I, "statistics.variance", a[0], a[1], false, out);
}

FN(s_stdev) {
    BIND("statistics.stdev", 1, "xs", "population");
    return spread(I, "statistics.stdev", a[0], a[1], true, out);
}

bool mod_statistics_init(Interp *I, ObjModule *m) {
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"mean", "statistics.mean", s_mean},
        {"median", "statistics.median", s_median},
        {"mode", "statistics.mode", s_mode},
        {"multimode", "statistics.multimode", s_multimode},
        {"min", "statistics.min", s_min},
        {"max", "statistics.max", s_max},
        {"variance", "statistics.variance", s_variance},
        {"stdev", "statistics.stdev", s_stdev},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    return true;
}
