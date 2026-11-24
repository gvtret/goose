#include <math.h>
#include <unistd.h>

int main(void) {
    if (fabs(-2.5) != 2.5 || fabsf(-2.5f) != 2.5f) {
        return 1;
    }
    if (floor(2.9) != 2.0 || ceil(2.1) != 3.0 || trunc(-2.9) != -2.0) {
        return 2;
    }
    if (round(2.5) != 3.0 || copysign(2.0, -1.0) != -2.0) {
        return 3;
    }
    if (fmod(7.0, 3.0) != 1.0 || fmodf(7.0f, 3.0f) != 1.0f) {
        return 4;
    }
    if (sqrt(9.0) != 3.0 || sqrtf(9.0f) != 3.0f) {
        return 5;
    }
    if (fma(2.0, 3.0, 4.0) != 10.0) {
        return 6;
    }
    double m;
    int e;
    if (frexp(8.0, &e) != 0.5 || e != 4) {
        return 7;
    }
    if (ldexp(0.5, 4) != 8.0) {
        return 8;
    }
    if (!isinf(1.0 / 0.0) || !isnan(0.0 / 0.0) || !isnan(NAN)) {
        return 9;
    }
    /* floor/ceil/trunc/round take the integral part from the exponent and
       the fraction bits, not from a long long conversion: values at and
       above 2^63, infinity and NaN stay as they are, and -0 keeps its sign. */
    double big[] = {1e19, 9223372036854775808.0, 18446744073709551616.0,
                    -1e19, -9223372036854775808.0};
    for (int i = 0; i < 5; i++) {
        double x = big[i];
        if (trunc(x) != x || floor(x) != x || ceil(x) != x || round(x) != x) {
            return 10;
        }
    }
    if (trunc(INFINITY) != INFINITY || floor(INFINITY) != INFINITY ||
        ceil(-INFINITY) != -INFINITY || round(INFINITY) != INFINITY) {
        return 11;
    }
    if (!isnan(trunc(NAN)) || !isnan(floor(NAN)) || !isnan(ceil(NAN)) ||
        !isnan(round(NAN))) {
        return 12;
    }
    /* 2^52 - 0.5 is the largest half with fraction bits to mask; the
       negative halves keep a negative zero. */
    if (floor(4503599627370495.5) != 4503599627370495.0 ||
        round(4503599627370495.5) != 4503599627370496.0) {
        return 13;
    }
    if (copysign(1.0, trunc(-0.5)) != -1.0 ||
        copysign(1.0, ceil(-0.5)) != -1.0 ||
        copysign(1.0, round(-0.4)) != -1.0 ||
        floor(-0.5) != -1.0 || ceil(-0.5) != 0.0) {
        return 14;
    }
    write(1, "ok math\n", 8);
    return 0;
}
