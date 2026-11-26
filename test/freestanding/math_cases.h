#ifndef GS_MATH_CASES_H
#define GS_MATH_CASES_H

#include <math.h>

/* The accuracy corpus is a pair of X-macro tables: X(case_name,
 * argument).  The harness instantiates one table per function under
 * test and prints one "<function> <case> <bits>" line per entry, so
 * a case is identified by its name, never by decimal formatting of
 * its argument.  The tanh_zone cases sit in the documented musl tanh
 * error zone and motivate the pre-approved 3 ULP tolerance in
 * mathcheck.py.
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
    X(subnormal, 0x1p-1074) \
    X(three_pi_div_4, 2.35619449019234492885) \
    X(five_pi_div_4, 3.92699081698724154808) \
    X(seven_pi_div_4, 5.49778714378213816731) \
    X(nine_pi_div_4, 7.06858347057703478654) \
    X(below_one, 0x1.fffffffffffffp-1) \
    X(above_one, 0x1.0000000000001p+0) \
    X(below_neg_one, -0x1.0000000000001p+0) \
    X(two, 2.0) \
    X(ten, 10.0) \
    X(sqrt2, 1.41421356237309504880) \
    X(ln2, 0.69314718055994530942) \
    X(e, 2.71828182845904523536) \
    X(tiny, 1e-8) \
    X(exp_overflow, 710.0) \
    X(exp_underflow, -745.0) \
    X(exp_underflow_zero, -746.0) \
    X(exp2_underflow, -1074.0) \
    X(pow2_ten, 1024.0) \
    X(neg_eight, -8.0) \
    X(tanh_zone_1, 0.1) \
    X(tanh_zone_2, 0.2) \
    X(tanh_zone_3, 0.2345) \
    X(tanh_zone_4, 0.2554)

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
    X(subnormal, 0x1p-149f) \
    X(three_pi_div_4, 2.35619449019234492885f) \
    X(five_pi_div_4, 3.92699081698724154808f) \
    X(seven_pi_div_4, 5.49778714378213816731f) \
    X(nine_pi_div_4, 7.06858347057703478654f) \
    X(below_one, 0x1.fffffep-1f) \
    X(above_one, 0x1.000002p+0f) \
    X(below_neg_one, -0x1.000002p+0f) \
    X(two, 2.0f) \
    X(ten, 10.0f) \
    X(sqrt2, 1.41421356237309504880f) \
    X(ln2, 0.69314718055994530942f) \
    X(e, 2.71828182845904523536f) \
    X(tiny, 1e-8f) \
    X(exp_overflow, 89.0f) \
    X(exp_underflow, -104.0f) \
    X(exp_underflow_zero, -105.0f) \
    X(exp2_overflow, 128.0f) \
    X(exp2_underflow, -149.0f) \
    X(pow2_ten, 1024.0f) \
    X(neg_eight, -8.0f) \
    X(tanh_zone_1, 0.1f) \
    X(tanh_zone_2, 0.2f) \
    X(tanh_zone_3, 0.2345f) \
    X(tanh_zone_4, 0.2554f)

/* Two-argument cases for atan2(y, x), pow(base, exp) and hypot(a, b)
 * (and their f variants): X(case_name, first, second).  The harness
 * keys a result by (function, case name), so the binary cases share
 * the corpus with the unary ones without further plumbing, and the
 * argument order follows each function's own signature.  The
 * arguments are exactly representable in long double, which the
 * oracle needs; INFINITY and NAN classify by kind. */

#define GS_MATH_BINARY_DOUBLE_CASES(X) \
    X(zero_zero, 0.0, 0.0) \
    X(neg_zero_zero, -0.0, 0.0) \
    X(zero_neg_zero, 0.0, -0.0) \
    X(neg_zero_neg_zero, -0.0, -0.0) \
    X(one_zero, 1.0, 0.0) \
    X(neg_one_zero, -1.0, 0.0) \
    X(zero_one, 0.0, 1.0) \
    X(zero_neg_one, 0.0, -1.0) \
    X(neg_zero_neg_one, -0.0, -1.0) \
    X(inf_one, INFINITY, 1.0) \
    X(neg_inf_one, -INFINITY, 1.0) \
    X(one_inf, 1.0, INFINITY) \
    X(one_neg_inf, 1.0, -INFINITY) \
    X(inf_inf, INFINITY, INFINITY) \
    X(neg_inf_inf, -INFINITY, INFINITY) \
    X(inf_neg_inf, INFINITY, -INFINITY) \
    X(neg_inf_neg_inf, -INFINITY, -INFINITY) \
    X(big_big, 1e300, 1e300) \
    X(big_neg_big, 1e300, -1e300) \
    X(big_one, 1e300, 1.0) \
    X(one_big, 1.0, 1e300) \
    X(subnormal_one, 0x1p-1074, 1.0) \
    X(neg_subnormal_one, -0x1p-1074, 1.0) \
    X(subnormal_neg_one, 0x1p-1074, -1.0) \
    X(nan_one, NAN, 1.0) \
    X(one_nan, 1.0, NAN) \
    X(two_ten, 2.0, 10.0) \
    X(two_half, 2.0, 0.5) \
    X(neg_two_half, -2.0, 0.5) \
    X(tiny_tiny, 0x1p-1074, 0x1p-1074) \
    X(neg_two_three, -2.0, 3.0) \
    X(huge_two, 1e300, 2.0) \
    X(two_neg_1074, 2.0, -1074.0) \
    X(three_four, 3.0, 4.0) \
    X(dbmax_dbmax, 0x1.fffffffffffffp+1023, 0x1.fffffffffffffp+1023)

#define GS_MATH_BINARY_FLOAT_CASES(X) \
    X(zero_zero, 0.0f, 0.0f) \
    X(neg_zero_zero, -0.0f, 0.0f) \
    X(zero_neg_zero, 0.0f, -0.0f) \
    X(neg_zero_neg_zero, -0.0f, -0.0f) \
    X(one_zero, 1.0f, 0.0f) \
    X(neg_one_zero, -1.0f, 0.0f) \
    X(zero_one, 0.0f, 1.0f) \
    X(zero_neg_one, 0.0f, -1.0f) \
    X(neg_zero_neg_one, -0.0f, -1.0f) \
    X(inf_one, INFINITY, 1.0f) \
    X(neg_inf_one, -INFINITY, 1.0f) \
    X(one_inf, 1.0f, INFINITY) \
    X(one_neg_inf, 1.0f, -INFINITY) \
    X(inf_inf, INFINITY, INFINITY) \
    X(neg_inf_inf, -INFINITY, INFINITY) \
    X(inf_neg_inf, INFINITY, -INFINITY) \
    X(neg_inf_neg_inf, -INFINITY, -INFINITY) \
    X(big_big, 1e38f, 1e38f) \
    X(big_neg_big, 1e38f, -1e38f) \
    X(big_one, 1e38f, 1.0f) \
    X(one_big, 1.0f, 1e38f) \
    X(subnormal_one, 0x1p-149f, 1.0f) \
    X(neg_subnormal_one, -0x1p-149f, 1.0f) \
    X(subnormal_neg_one, 0x1p-149f, -1.0f) \
    X(nan_one, NAN, 1.0f) \
    X(one_nan, 1.0f, NAN) \
    X(two_ten, 2.0f, 10.0f) \
    X(two_half, 2.0f, 0.5f) \
    X(neg_two_half, -2.0f, 0.5f) \
    X(tiny_tiny, 0x1p-149f, 0x1p-149f) \
    X(neg_two_three, -2.0f, 3.0f) \
    X(huge_two, 1e38f, 2.0f) \
    X(two_neg_149, 2.0f, -149.0f) \
    X(three_four, 3.0f, 4.0f) \
    X(fltmax_fltmax, 0x1.fffffep+127f, 0x1.fffffep+127f)

#endif
