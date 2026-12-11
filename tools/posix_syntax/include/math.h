#ifndef STUB_MATH_H
#define STUB_MATH_H
#include "_feat.h"
#define HUGE_VAL (__builtin_huge_val())
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf_sign(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
#define fpclassify(x) __builtin_fpclassify(0, 1, 4, 3, 2, x)
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
double sqrt(double);
double cbrt(double);
double pow(double, double);
double exp(double);
double exp2(double);
double expm1(double);
double log(double);
double log10(double);
double log2(double);
double log1p(double);
double sin(double);
double cos(double);
double tan(double);
double asin(double);
double acos(double);
double atan(double);
double atan2(double, double);
double sinh(double);
double cosh(double);
double tanh(double);
double asinh(double);
double acosh(double);
double atanh(double);
double floor(double);
double ceil(double);
double trunc(double);
double round(double);
double nearbyint(double);
double rint(double);
long lround(double);
long long llround(double);
long long llrint(double);
double fabs(double);
double fmod(double, double);
double remainder(double, double);
double hypot(double, double);
double frexp(double, int *);
double ldexp(double, int);
double modf(double, double *);
double copysign(double, double);
double nextafter(double, double);
double fmax(double, double);
double fmin(double, double);
double erf(double);
double erfc(double);
double tgamma(double);
double lgamma(double);
double scalbn(double, int);
float fabsf(float);
long double fabsl(long double);
#if S_USE_MISC
#define M_PI 3.14159265358979323846
#define M_E 2.7182818284590452354
#endif
#endif
