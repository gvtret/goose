/* Three-way accuracy probe for the freestanding math functions.
 *
 * The fixture covers all 40 libgs_c math symbols: sin, cos, tan, asin,
 * acos, atan, atan2, exp, exp2, expm1, log, log2, log10, log1p, pow,
 * hypot, cbrt, sinh, cosh and tanh, each with its f variant.  Build
 * modes:
 *   GS_MATH_FREESTANDING (default, -DGS_MATH_FREESTANDING): call the
 *     freestanding functions from libgs_c, linked without the system libc;
 *   GS_MATH_GLIBC (-DGS_MATH_GLIBC, hosted -lm): call the glibc functions
 *     as a regression signal against a second implementation;
 *   GS_MATH_LONGDOUBLE (-DGS_MATH_LONGDOUBLE, hosted -lm): call the
 *     matching <function>l oracle (atan2l for atan2) and print the
 *     reference as two doubles, hi and lo, so mathcheck.py can
 *     rebuild the exact value as a rational sum.
 *
 * Results travel as bits only: the freestanding printf does not format
 * doubles accurately enough for a ULP comparison.
 *
 * Output lines:
 *   <function> <case> <hex64>              double result
 *   <function> <case> <hex32>              float result
 *   <function> <case> <hi_hex64> <lo_hex64> long double reference
 *
 * atan2, pow and hypot (and their f variants) take two arguments; their
 * cases come from the binary tables and print in the same shape, keyed
 * by (function, case) alone.  tanh and tanhf are documented at
 * 3 ULP, every other function at 2.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "math_cases.h"

union gs_double_bits {
    double value;
    uint64_t bits;
};

union gs_float_bits {
    float value;
    uint32_t bits;
};

#if defined(GS_MATH_LONGDOUBLE)
/* The hi part is the long double result rounded to double, lo the
 * leftover: hi + lo reproduces the 64-bit mantissa of the reference. */
static void print_reference(const char *name, const char *case_name,
                            long double value) {
    union gs_double_bits hi = {(double)value};
    union gs_double_bits lo = {(double)(value - (long double)hi.value)};
    printf("%s %s %016llx %016llx\n", name, case_name,
           (unsigned long long)hi.bits, (unsigned long long)lo.bits);
}
#else
static void print_double(const char *name, const char *case_name,
                         double value) {
    union gs_double_bits u = {value};
    printf("%s %s %016llx\n", name, case_name, (unsigned long long)u.bits);
}

static void print_float(const char *name, const char *case_name, float value) {
    union gs_float_bits u = {value};
    printf("%s %s %08x\n", name, case_name, (unsigned int)u.bits);
}
#endif

#if defined(GS_MATH_LONGDOUBLE)
static void run_sin(void) {
#define CASE(case_name, argument) \
    print_reference("sin", #case_name, sinl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_sinf(void) {
#define CASE(case_name, argument) \
    print_reference("sinf", #case_name, sinl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_cos(void) {
#define CASE(case_name, argument) \
    print_reference("cos", #case_name, cosl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_cosf(void) {
#define CASE(case_name, argument) \
    print_reference("cosf", #case_name, cosl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_tan(void) {
#define CASE(case_name, argument) \
    print_reference("tan", #case_name, tanl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_tanf(void) {
#define CASE(case_name, argument) \
    print_reference("tanf", #case_name, tanl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_asin(void) {
#define CASE(case_name, argument) \
    print_reference("asin", #case_name, asinl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_asinf(void) {
#define CASE(case_name, argument) \
    print_reference("asinf", #case_name, asinl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_acos(void) {
#define CASE(case_name, argument) \
    print_reference("acos", #case_name, acosl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_acosf(void) {
#define CASE(case_name, argument) \
    print_reference("acosf", #case_name, acosl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_atan(void) {
#define CASE(case_name, argument) \
    print_reference("atan", #case_name, atanl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_atanf(void) {
#define CASE(case_name, argument) \
    print_reference("atanf", #case_name, atanl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_atan2(void) {
#define CASE(case_name, y, x) \
    print_reference("atan2", #case_name, \
                    atan2l((long double)(y), (long double)(x)));
    GS_MATH_BINARY_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_atan2f(void) {
#define CASE(case_name, y, x) \
    print_reference("atan2f", #case_name, \
                    atan2l((long double)(float)(y), (long double)(float)(x)));
    GS_MATH_BINARY_FLOAT_CASES(CASE)
#undef CASE
}

static void run_exp(void) {
#define CASE(case_name, argument) \
    print_reference("exp", #case_name, expl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_expf(void) {
#define CASE(case_name, argument) \
    print_reference("expf", #case_name, expl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_exp2(void) {
#define CASE(case_name, argument) \
    print_reference("exp2", #case_name, exp2l((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_exp2f(void) {
#define CASE(case_name, argument) \
    print_reference("exp2f", #case_name, exp2l((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_expm1(void) {
#define CASE(case_name, argument) \
    print_reference("expm1", #case_name, expm1l((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_expm1f(void) {
#define CASE(case_name, argument) \
    print_reference("expm1f", #case_name, expm1l((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log(void) {
#define CASE(case_name, argument) \
    print_reference("log", #case_name, logl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_logf(void) {
#define CASE(case_name, argument) \
    print_reference("logf", #case_name, logl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log2(void) {
#define CASE(case_name, argument) \
    print_reference("log2", #case_name, log2l((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_log2f(void) {
#define CASE(case_name, argument) \
    print_reference("log2f", #case_name, log2l((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log10(void) {
#define CASE(case_name, argument) \
    print_reference("log10", #case_name, log10l((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_log10f(void) {
#define CASE(case_name, argument) \
    print_reference("log10f", #case_name, log10l((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log1p(void) {
#define CASE(case_name, argument) \
    print_reference("log1p", #case_name, log1pl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_log1pf(void) {
#define CASE(case_name, argument) \
    print_reference("log1pf", #case_name, log1pl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_pow(void) {
#define CASE(case_name, y, x) \
    print_reference("pow", #case_name, \
                    powl((long double)(y), (long double)(x)));
    GS_MATH_BINARY_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_powf(void) {
#define CASE(case_name, y, x) \
    print_reference("powf", #case_name, \
                    powl((long double)(float)(y), (long double)(float)(x)));
    GS_MATH_BINARY_FLOAT_CASES(CASE)
#undef CASE
}

static void run_hypot(void) {
#define CASE(case_name, y, x) \
    print_reference("hypot", #case_name, \
                    hypotl((long double)(y), (long double)(x)));
    GS_MATH_BINARY_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_hypotf(void) {
#define CASE(case_name, y, x) \
    print_reference("hypotf", #case_name, \
                    hypotl((long double)(float)(y), (long double)(float)(x)));
    GS_MATH_BINARY_FLOAT_CASES(CASE)
#undef CASE
}

static void run_cbrt(void) {
#define CASE(case_name, argument) \
    print_reference("cbrt", #case_name, cbrtl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_cbrtf(void) {
#define CASE(case_name, argument) \
    print_reference("cbrtf", #case_name, \
                    cbrtl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_sinh(void) {
#define CASE(case_name, argument) \
    print_reference("sinh", #case_name, sinhl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_sinhf(void) {
#define CASE(case_name, argument) \
    print_reference("sinhf", #case_name, sinhl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_cosh(void) {
#define CASE(case_name, argument) \
    print_reference("cosh", #case_name, coshl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_coshf(void) {
#define CASE(case_name, argument) \
    print_reference("coshf", #case_name, coshl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_tanh(void) {
#define CASE(case_name, argument) \
    print_reference("tanh", #case_name, tanhl((long double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_tanhf(void) {
#define CASE(case_name, argument) \
    print_reference("tanhf", #case_name, tanhl((long double)(float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}
#else
static void run_sin(void) {
#define CASE(case_name, argument) \
    print_double("sin", #case_name, sin((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_sinf(void) {
#define CASE(case_name, argument) \
    print_float("sinf", #case_name, sinf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_cos(void) {
#define CASE(case_name, argument) \
    print_double("cos", #case_name, cos((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_cosf(void) {
#define CASE(case_name, argument) \
    print_float("cosf", #case_name, cosf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_tan(void) {
#define CASE(case_name, argument) \
    print_double("tan", #case_name, tan((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_tanf(void) {
#define CASE(case_name, argument) \
    print_float("tanf", #case_name, tanf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_asin(void) {
#define CASE(case_name, argument) \
    print_double("asin", #case_name, asin((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_asinf(void) {
#define CASE(case_name, argument) \
    print_float("asinf", #case_name, asinf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_acos(void) {
#define CASE(case_name, argument) \
    print_double("acos", #case_name, acos((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_acosf(void) {
#define CASE(case_name, argument) \
    print_float("acosf", #case_name, acosf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_atan(void) {
#define CASE(case_name, argument) \
    print_double("atan", #case_name, atan((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_atanf(void) {
#define CASE(case_name, argument) \
    print_float("atanf", #case_name, atanf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_atan2(void) {
#define CASE(case_name, y, x) \
    print_double("atan2", #case_name, atan2((double)(y), (double)(x)));
    GS_MATH_BINARY_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_atan2f(void) {
#define CASE(case_name, y, x) \
    print_float("atan2f", #case_name, atan2f((float)(y), (float)(x)));
    GS_MATH_BINARY_FLOAT_CASES(CASE)
#undef CASE
}

static void run_exp(void) {
#define CASE(case_name, argument) \
    print_double("exp", #case_name, exp((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_expf(void) {
#define CASE(case_name, argument) \
    print_float("expf", #case_name, expf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_exp2(void) {
#define CASE(case_name, argument) \
    print_double("exp2", #case_name, exp2((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_exp2f(void) {
#define CASE(case_name, argument) \
    print_float("exp2f", #case_name, exp2f((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_expm1(void) {
#define CASE(case_name, argument) \
    print_double("expm1", #case_name, expm1((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_expm1f(void) {
#define CASE(case_name, argument) \
    print_float("expm1f", #case_name, expm1f((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log(void) {
#define CASE(case_name, argument) \
    print_double("log", #case_name, log((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_logf(void) {
#define CASE(case_name, argument) \
    print_float("logf", #case_name, logf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log2(void) {
#define CASE(case_name, argument) \
    print_double("log2", #case_name, log2((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_log2f(void) {
#define CASE(case_name, argument) \
    print_float("log2f", #case_name, log2f((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log10(void) {
#define CASE(case_name, argument) \
    print_double("log10", #case_name, log10((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_log10f(void) {
#define CASE(case_name, argument) \
    print_float("log10f", #case_name, log10f((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_log1p(void) {
#define CASE(case_name, argument) \
    print_double("log1p", #case_name, log1p((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_log1pf(void) {
#define CASE(case_name, argument) \
    print_float("log1pf", #case_name, log1pf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_pow(void) {
#define CASE(case_name, y, x) \
    print_double("pow", #case_name, pow((double)(y), (double)(x)));
    GS_MATH_BINARY_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_powf(void) {
#define CASE(case_name, y, x) \
    print_float("powf", #case_name, powf((float)(y), (float)(x)));
    GS_MATH_BINARY_FLOAT_CASES(CASE)
#undef CASE
}

static void run_hypot(void) {
#define CASE(case_name, y, x) \
    print_double("hypot", #case_name, hypot((double)(y), (double)(x)));
    GS_MATH_BINARY_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_hypotf(void) {
#define CASE(case_name, y, x) \
    print_float("hypotf", #case_name, hypotf((float)(y), (float)(x)));
    GS_MATH_BINARY_FLOAT_CASES(CASE)
#undef CASE
}

static void run_cbrt(void) {
#define CASE(case_name, argument) \
    print_double("cbrt", #case_name, cbrt((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_cbrtf(void) {
#define CASE(case_name, argument) \
    print_float("cbrtf", #case_name, cbrtf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_sinh(void) {
#define CASE(case_name, argument) \
    print_double("sinh", #case_name, sinh((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_sinhf(void) {
#define CASE(case_name, argument) \
    print_float("sinhf", #case_name, sinhf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_cosh(void) {
#define CASE(case_name, argument) \
    print_double("cosh", #case_name, cosh((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_coshf(void) {
#define CASE(case_name, argument) \
    print_float("coshf", #case_name, coshf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}

static void run_tanh(void) {
#define CASE(case_name, argument) \
    print_double("tanh", #case_name, tanh((double)(argument)));
    GS_MATH_DOUBLE_CASES(CASE)
#undef CASE
}

static void run_tanhf(void) {
#define CASE(case_name, argument) \
    print_float("tanhf", #case_name, tanhf((float)(argument)));
    GS_MATH_FLOAT_CASES(CASE)
#undef CASE
}
#endif

int main(void) {
    run_sin();
    run_sinf();
    run_cos();
    run_cosf();
    run_tan();
    run_tanf();
    run_asin();
    run_asinf();
    run_acos();
    run_acosf();
    run_atan();
    run_atanf();
    run_atan2();
    run_atan2f();
    run_exp();
    run_expf();
    run_exp2();
    run_exp2f();
    run_expm1();
    run_expm1f();
    run_log();
    run_logf();
    run_log2();
    run_log2f();
    run_log10();
    run_log10f();
    run_log1p();
    run_log1pf();
    run_pow();
    run_powf();
    run_hypot();
    run_hypotf();
    run_cbrt();
    run_cbrtf();
    run_sinh();
    run_sinhf();
    run_cosh();
    run_coshf();
    run_tanh();
    run_tanhf();
    fflush(stdout);
    return 0;
}
