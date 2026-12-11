/* Built-in module `math`. Functions take ints or floats (never bool) and
 * return floats unless noted; an infinite result from finite inputs raises
 * OverflowError `Number too big in math.NAME().` (nan: ValueError). abs, round, min and max are the built-ins. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "buf.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "table.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#define M_E 2.7182818284590452354
#endif

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* `<fq>() <what>, got <repr>.` as a ValueError; always false. */
static bool domain_error(Interp *I, const char *fq, const char *what, Value v) {
    Buf b;
    buf_init(&b);
    if (!value_repr(I, v, &b)) {
        buf_free(&b);
        return false;
    }
    buf_append(&b, "", 1);
    nya_raise(I, ERR_VALUE, "%s() %s, got %s.", fq, what, b.data);
    buf_free(&b);
    return false;
}

static bool finite_result(Interp *I, const char *fq, double r, bool inputs_finite, Value *out) {
    if (inputs_finite && isinf(r)) return nya_raise(I, ERR_OVERFLOW, "Number too big in %s().", fq);
    if (inputs_finite && isnan(r))
        return nya_raise(I, ERR_VALUE, "%s() got a value it can't handle.", fq);
    *out = V_FLOAT(r);
    return true;
}

#define MATH1(cname, fq, EXPR)                                                                   \
    FN(cname) {                                                                                  \
        BIND(fq, 1, "x");                                                                        \
        double x;                                                                                \
        if (!arg_num(I, fq, "x", a[0], &x)) return false;                                        \
        return finite_result(I, fq, (EXPR), isfinite(x), out);                                   \
    }

/* libc cbrt is not correctly rounded everywhere (glibc gives cbrt(27) = 3.0000000000000004);
 * one Newton step in long double fixes the last bit, so perfect cubes come out exact. */
static double nya_cbrt(double x) {
    double y = cbrt(x);
    if (!isfinite(y) || y == 0.0) return y;
    long double ly = y;
    ly -= (ly * ly * ly - (long double)x) / (3.0L * ly * ly);
    return (double)ly;
}

MATH1(m_cbrt, "math.cbrt", nya_cbrt(x))
MATH1(m_sin, "math.sin", sin(x))
MATH1(m_cos, "math.cos", cos(x))
MATH1(m_tan, "math.tan", tan(x))
MATH1(m_atan, "math.atan", atan(x))
MATH1(m_sinh, "math.sinh", sinh(x))
MATH1(m_cosh, "math.cosh", cosh(x))
MATH1(m_tanh, "math.tanh", tanh(x))
MATH1(m_exp, "math.exp", exp(x))
MATH1(m_degrees, "math.degrees", x * 180.0 / M_PI)
MATH1(m_radians, "math.radians", x * M_PI / 180.0)

/* Domain-checked one-argument functions (nan passes through). */
#define MATH1D(cname, fq, BAD, WHAT, EXPR)                                                       \
    FN(cname) {                                                                                  \
        BIND(fq, 1, "x");                                                                        \
        double x;                                                                                \
        if (!arg_num(I, fq, "x", a[0], &x)) return false;                                        \
        if (BAD) return domain_error(I, fq, WHAT, a[0]);                                         \
        return finite_result(I, fq, (EXPR), isfinite(x), out);                                   \
    }

MATH1D(m_sqrt, "math.sqrt", x < 0, "needs a number >= 0", sqrt(x))
MATH1D(m_asin, "math.asin", x < -1 || x > 1, "needs a number from -1 to 1", asin(x))
MATH1D(m_acos, "math.acos", x < -1 || x > 1, "needs a number from -1 to 1", acos(x))
MATH1D(m_log2, "math.log2", x <= 0, "needs a number above 0", log2(x))
MATH1D(m_log10, "math.log10", x <= 0, "needs a number above 0", log10(x))

FN(m_log) {
    BIND("math.log", 1, "x", "base");
    double x, base = M_E;
    if (!arg_num(I, "math.log", "x", a[0], &x)) return false;
    bool has_base = !IS_UNDEF(a[1]);
    if (has_base && !arg_num(I, "math.log", "base", a[1], &base)) return false;
    if (x <= 0) return domain_error(I, "math.log", "needs a number above 0", a[0]);
    if (!has_base) return finite_result(I, "math.log", log(x), isfinite(x), out);
    if (base <= 0 || base == 1)
        return domain_error(I, "math.log", "base must be above 0 and not 1", a[1]);
    double r = base == 10 ? log10(x) : base == 2 ? log2(x) : log(x) / log(base);
    return finite_result(I, "math.log", r, isfinite(x) && isfinite(base), out);
}

FN(m_pow) {
    BIND("math.pow", 2, "x", "y");
    double x, y;
    if (!arg_num(I, "math.pow", "x", a[0], &x) || !arg_num(I, "math.pow", "y", a[1], &y))
        return false;
    /* Exactly the `**` operator's checks (eval.c), also for inf and nan exponents. */
    if (x == 0 && y < 0) return nya_raise(I, ERR_ZERO_DIV, "Division by zero.");
    if (x < 0 && y != floor(y))
        return nya_raise(I, ERR_VALUE, "Can't raise a negative number to a fractional power.");
    return finite_result(I, "math.pow", pow(x, y), isfinite(x) && isfinite(y), out);
}

FN(m_atan2) {
    BIND("math.atan2", 2, "y", "x");
    double y, x;
    if (!arg_num(I, "math.atan2", "y", a[0], &y) || !arg_num(I, "math.atan2", "x", a[1], &x))
        return false;
    return finite_result(I, "math.atan2", atan2(y, x), isfinite(x) && isfinite(y), out);
}

FN(m_hypot) {
    BIND("math.hypot", 2, "x", "y");
    double x, y;
    if (!arg_num(I, "math.hypot", "x", a[0], &x) || !arg_num(I, "math.hypot", "y", a[1], &y))
        return false;
    return finite_result(I, "math.hypot", hypot(x, y), isfinite(x) && isfinite(y), out);
}

/* floor / ceil / trunc: an int stays, a float becomes an int (inf, nan and huge values refuse). */
static bool to_whole(Interp *I, const char *fq, Value v, double (*op)(double), Value *out) {
    if (IS_INT(v)) {
        *out = v;
        return true;
    }
    double x = v.as.f;
    if (isnan(x) || isinf(x)) {
        Buf b;
        buf_init(&b);
        if (!value_repr(I, v, &b)) {
            buf_free(&b);
            return false;
        }
        buf_append(&b, "", 1);
        nya_raise(I, ERR_VALUE, "Can't turn %s into a whole number.", b.data);
        buf_free(&b);
        return false;
    }
    double r = op(x);
    if (r >= 9223372036854775808.0 || r < -9223372036854775808.0)
        return nya_raise(I, ERR_OVERFLOW, "Number too big in %s().", fq);
    *out = V_INT((int64_t)r);
    return true;
}

#define WHOLE(cname, fq, OP)                                                                     \
    FN(cname) {                                                                                  \
        BIND(fq, 1, "x");                                                                        \
        double x;                                                                                \
        if (!arg_num(I, fq, "x", a[0], &x)) return false;                                        \
        return to_whole(I, fq, a[0], OP, out);                                                   \
    }

WHOLE(m_floor, "math.floor", floor)
WHOLE(m_ceil, "math.ceil", ceil)
WHOLE(m_trunc, "math.trunc", trunc)

/* -1 / 0 / 1 as an int; nan stays nan. */
FN(m_sign) {
    BIND("math.sign", 1, "x");
    double x;
    if (!arg_num(I, "math.sign", "x", a[0], &x)) return false;
    if (isnan(x)) *out = V_FLOAT(x);
    else *out = V_INT(x > 0 ? 1 : x < 0 ? -1 : 0);
    return true;
}

/* The one of x, lo, hi that is the answer keeps its own type (clamp(15, 0, 10) is the int 10). */
FN(m_clamp) {
    BIND("math.clamp", 3, "x", "lo", "hi");
    double x, lo, hi;
    if (!arg_num(I, "math.clamp", "x", a[0], &x) || !arg_num(I, "math.clamp", "lo", a[1], &lo) ||
        !arg_num(I, "math.clamp", "hi", a[2], &hi))
        return false;
    bool ints = IS_INT(a[0]) && IS_INT(a[1]) && IS_INT(a[2]);
    bool bad = ints ? a[1].as.i > a[2].as.i : lo > hi;
    if (bad) {
        Buf l, h;
        buf_init(&l);
        buf_init(&h);
        if (value_repr(I, a[1], &l) && value_repr(I, a[2], &h)) {
            buf_append(&l, "", 1);
            buf_append(&h, "", 1);
            nya_raise(I, ERR_VALUE, "math.clamp() needs lo <= hi, got lo %s and hi %s.", l.data,
                      h.data);
        }
        buf_free(&l);
        buf_free(&h);
        return false;
    }
    bool below = ints ? a[0].as.i < a[1].as.i : x < lo;
    bool above = ints ? a[0].as.i > a[2].as.i : x > hi;
    *out = below ? a[1] : above ? a[2] : a[0];
    return true;
}

static uint64_t magnitude(int64_t v) { return v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v; }

static uint64_t gcd_u(uint64_t x, uint64_t y) {
    while (y) {
        uint64_t t = x % y;
        x = y;
        y = t;
    }
    return x;
}

FN(m_gcd) {
    BIND("math.gcd", 2, "a", "b");
    int64_t x, y;
    if (!arg_int(I, "math.gcd", "a", a[0], &x) || !arg_int(I, "math.gcd", "b", a[1], &y))
        return false;
    uint64_t g = gcd_u(magnitude(x), magnitude(y));
    if (g > (uint64_t)INT64_MAX) return nya_raise(I, ERR_OVERFLOW, "Integer overflow in math.gcd().");
    *out = V_INT((int64_t)g);
    return true;
}

FN(m_lcm) {
    BIND("math.lcm", 2, "a", "b");
    int64_t x, y;
    if (!arg_int(I, "math.lcm", "a", a[0], &x) || !arg_int(I, "math.lcm", "b", a[1], &y))
        return false;
    uint64_t ux = magnitude(x), uy = magnitude(y);
    if (ux == 0 || uy == 0) {
        *out = V_INT(0);
        return true;
    }
    uint64_t q = ux / gcd_u(ux, uy), r;
    if (__builtin_mul_overflow(q, uy, &r) || r > (uint64_t)INT64_MAX)
        return nya_raise(I, ERR_OVERFLOW, "Integer overflow in math.lcm().");
    *out = V_INT((int64_t)r);
    return true;
}

FN(m_factorial) {
    BIND("math.factorial", 1, "n");
    int64_t n;
    if (!arg_int(I, "math.factorial", "n", a[0], &n)) return false;
    if (n < 0) return domain_error(I, "math.factorial", "needs a whole number >= 0", a[0]);
    uint64_t r = 1;
    for (int64_t i = 2; i <= n; i++)
        if (__builtin_mul_overflow(r, (uint64_t)i, &r) || r > (uint64_t)INT64_MAX)
            return nya_raise(I, ERR_OVERFLOW, "math.factorial(%lld) is too big for a whole number.",
                             (long long)n);
    *out = V_INT((int64_t)r);
    return true;
}

FN(m_is_nan) {
    BIND("math.is_nan", 1, "x");
    double x;
    if (!arg_num(I, "math.is_nan", "x", a[0], &x)) return false;
    *out = V_BOOL(isnan(x));
    return true;
}

FN(m_is_inf) {
    BIND("math.is_inf", 1, "x");
    double x;
    if (!arg_num(I, "math.is_inf", "x", a[0], &x)) return false;
    *out = V_BOOL(isinf(x));
    return true;
}

bool mod_math_init(Interp *I, ObjModule *m) {
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"sqrt", "math.sqrt", m_sqrt}, {"cbrt", "math.cbrt", m_cbrt}, {"pow", "math.pow", m_pow},
        {"floor", "math.floor", m_floor}, {"ceil", "math.ceil", m_ceil},
        {"trunc", "math.trunc", m_trunc}, {"clamp", "math.clamp", m_clamp},
        {"sign", "math.sign", m_sign}, {"sin", "math.sin", m_sin}, {"cos", "math.cos", m_cos},
        {"tan", "math.tan", m_tan}, {"asin", "math.asin", m_asin}, {"acos", "math.acos", m_acos},
        {"atan", "math.atan", m_atan}, {"atan2", "math.atan2", m_atan2},
        {"sinh", "math.sinh", m_sinh}, {"cosh", "math.cosh", m_cosh}, {"tanh", "math.tanh", m_tanh},
        {"degrees", "math.degrees", m_degrees}, {"radians", "math.radians", m_radians},
        {"log", "math.log", m_log}, {"log2", "math.log2", m_log2}, {"log10", "math.log10", m_log10},
        {"exp", "math.exp", m_exp}, {"hypot", "math.hypot", m_hypot}, {"gcd", "math.gcd", m_gcd},
        {"lcm", "math.lcm", m_lcm}, {"factorial", "math.factorial", m_factorial},
        {"is_nan", "math.is_nan", m_is_nan}, {"is_inf", "math.is_inf", m_is_inf},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    static const struct {
        const char *name;
        double v;
    } consts[] = {{"pi", M_PI}, {"e", M_E}, {"tau", 2 * M_PI}, {"inf", INFINITY}, {"nan", NAN}};
    for (size_t i = 0; i < sizeof consts / sizeof consts[0]; i++)
        if (!module_add_value(I, m, consts[i].name, V_FLOAT(consts[i].v))) return false;
    /* abs, round, min, max are the built-ins themselves. */
    static const char *const same[] = {"abs", "round", "min", "max"};
    for (size_t i = 0; i < sizeof same / sizeof same[0]; i++) {
        ObjStr *k = str_intern(I, same[i], strlen(same[i]));
        Value v;
        bool found;
        bool ok = table_get(I, &I->builtins, V_OBJ(k), &v, &found);
        NYA_ASSERT(ok && found); /* a renamed built-in must not silently lose its alias */
        if (!module_add_value(I, m, same[i], v)) return false;
    }
    return true;
}
