/* Three-way accuracy probe for the freestanding math functions.
 *
 * Build modes:
 *   GS_MATH_FREESTANDING (default, -DGS_MATH_FREESTANDING): call sin and
 *     sinf from libgs_c, linked without the system libc;
 *   GS_MATH_GLIBC (-DGS_MATH_GLIBC, hosted -lm): call the glibc sin and
 *     sinf as a regression signal against a second implementation;
 *   GS_MATH_LONGDOUBLE (-DGS_MATH_LONGDOUBLE, hosted -lm): call sinl and
 *     print the reference as two doubles, hi and lo, so mathcheck.py can
 *     rebuild the exact value as a rational sum.
 *
 * Results travel as bits only: the freestanding printf does not format
 * doubles accurately enough for a ULP comparison.
 *
 * Output lines:
 *   <function> <case> <hex64>              double result
 *   <function> <case> <hex32>              float result
 *   <function> <case> <hi_hex64> <lo_hex64> long double reference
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
#endif

int main(void) {
    run_sin();
    run_sinf();
    fflush(stdout);
    return 0;
}
