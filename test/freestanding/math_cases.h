#ifndef GS_MATH_CASES_H
#define GS_MATH_CASES_H

#include <math.h>

/* The accuracy corpus is a pair of X-macro tables: X(case_name,
 * argument).  The harness instantiates one table per function under
 * test and prints one "<function> <case> <bits>" line per entry, so
 * a case is identified by its name, never by decimal formatting of
 * its argument.
 *
 * The double table also feeds the long double reference: the argument
 * converts to long double exactly.  The float table is separate because
 * a float cannot hold the double magnitudes: 1e300 is inf in float,
 * and 0x1p-149f is the smallest float subnormal. */

#define GS_MATH_DOUBLE_CASES(X) \
    X(zero, 0.0) \
    X(neg_zero, -0.0) \
    X(half, 0.5) \
    X(one, 1.0) \
    X(neg_one, -1.0) \
    X(pi_div_2, 1.57079632679489661923) \
    X(pi, 3.14159265358979323846) \
    X(three_pi_div_2, 4.71238898038468985769) \
    X(big, 1e100) \
    X(huge, 1e300) \
    X(neg_huge, -1e300) \
    X(inf, INFINITY) \
    X(nan, NAN) \
    X(subnormal, 0x1p-1074)

#define GS_MATH_FLOAT_CASES(X) \
    X(zero, 0.0f) \
    X(neg_zero, -0.0f) \
    X(half, 0.5f) \
    X(one, 1.0f) \
    X(neg_one, -1.0f) \
    X(pi_div_2, 1.57079632679489661923f) \
    X(pi, 3.14159265358979323846f) \
    X(three_pi_div_2, 4.71238898038468985769f) \
    X(big, 1e30f) \
    X(huge, 1e38f) \
    X(neg_huge, -1e38f) \
    X(inf, INFINITY) \
    X(nan, NAN) \
    X(subnormal, 0x1p-149f)

#endif
