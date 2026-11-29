#include <math.h>

/* Bit-level implementations of the math core. Transcendental functions
 * are declared in math.h and implemented in a later stage; the runtime
 * only references them if a program uses them. */

union gs_double_bits {
    double value;
    unsigned long long bits;
};

union gs_float_bits {
    float value;
    unsigned int bits;
};

double fabs(double x) {
    union gs_double_bits u = {x};
    u.bits &= 0x7fffffffffffffffull;
    return u.value;
}

float fabsf(float x) {
    union gs_float_bits u = {x};
    u.bits &= 0x7fffffffu;
    return u.value;
}

double copysign(double x, double y) {
    union gs_double_bits a = {x};
    union gs_double_bits b = {y};
    a.bits = (a.bits & 0x7fffffffffffffffull) |
             (b.bits & 0x8000000000000000ull);
    return a.value;
}

float copysignf(float x, float y) {
    union gs_float_bits a = {x};
    union gs_float_bits b = {y};
    a.bits = (a.bits & 0x7fffffffu) | (b.bits & 0x80000000u);
    return a.value;
}

/* floor, ceil, trunc and round share the integral part. It comes from the
 * IEEE exponent and fraction bits, not from a long long conversion, which
 * is undefined for |x| >= 2^63 and for NaN and infinity. A value whose
 * magnitude is integral already is returned unchanged, so infinity, NaN
 * and -0 pass through with their sign. */
static double integral_part(double x) {
    union gs_double_bits u = {x};
    int exponent = (int)((u.bits >> 52) & 0x7ff);
    if (exponent >= 0x7ff) {           /* infinity or NaN */
        return x;
    }
    if (exponent >= 1075) {            /* |x| >= 2^52: already integral */
        return x;
    }
    if (exponent <= 1022) {            /* |x| < 1: only the sign remains */
        u.bits &= 0x8000000000000000ull;
        return u.value;
    }
    /* Clear the 1075 - exponent fraction bits below the binary point. */
    u.bits &= ~((1ull << (1075 - exponent)) - 1);
    return u.value;
}

double floor(double x) {
    double whole = integral_part(x);
    if (whole == x) {
        return x;
    }
    return x < 0.0 ? whole - 1.0 : whole;
}

float floorf(float x) {
    return (float)floor((double)x);
}

double ceil(double x) {
    double whole = integral_part(x);
    if (whole == x) {
        return x;
    }
    return x > 0.0 ? whole + 1.0 : whole;
}

float ceilf(float x) {
    return (float)ceil((double)x);
}

double trunc(double x) {
    return integral_part(x);
}

float truncf(float x) {
    return (float)trunc((double)x);
}

/* Halfway cases go away from zero; the fraction of the masked value has
 * the sign of x, so both comparisons are exact in the fraction's range. */
double round(double x) {
    double whole = integral_part(x);
    if (whole == x) {
        return x;
    }
    double fraction = x - whole;
    if (fraction >= 0.5) {
        return whole + 1.0;
    }
    if (fraction <= -0.5) {
        return whole - 1.0;
    }
    return whole;
}

float roundf(float x) {
    return (float)round((double)x);
}

/* The square roots are the only math core functions with an
 * architecture-specific instruction; both are IEEE correctly rounded
 * and -ffp-contract=off does not touch them. */
double sqrt(double x) {
    double result;
#if defined(__aarch64__)
    __asm__("fsqrt %d0, %d1" : "=w"(result) : "w"(x));
#elif defined(__x86_64__)
    __asm__("sqrtsd %1, %0" : "=x"(result) : "x"(x));
#else
#error "libgs_c math: sqrt has no instruction for this architecture"
#endif
    return result;
}

float sqrtf(float x) {
    float result;
#if defined(__aarch64__)
    __asm__("fsqrt %s0, %s1" : "=w"(result) : "w"(x));
#elif defined(__x86_64__)
    __asm__("sqrtss %1, %0" : "=x"(result) : "x"(x));
#else
#error "libgs_c math: sqrtf has no instruction for this architecture"
#endif
    return result;
}

double fma(double x, double y, double z) {
    return x * y + z;
}

float fmaf(float x, float y, float z) {
    return x * y + z;
}

double fmod(double x, double y) {
    double quotient = x / y;
    long long whole = (long long)quotient;
    double result = x - (double)whole * y;
    if (result < 0.0) {
        result += y;
    } else if (result >= y) {
        result -= y;
    }
    return result;
}

float fmodf(float x, float y) {
    return (float)fmod((double)x, (double)y);
}

double frexp(double x, int *exp) {
    if (x == 0.0) {
        *exp = 0;
        return 0.0;
    }
    union gs_double_bits u = {x};
    int exponent = (int)((u.bits >> 52) & 0x7ff) - 1022;
    u.bits = (u.bits & 0x800fffffffffffffull) | (1022ull << 52);
    *exp = exponent;
    return u.value;
}

double ldexp(double x, int exp) {
    while (exp > 0) {
        x *= 2.0;
        exp--;
    }
    while (exp < 0) {
        x *= 0.5;
        exp++;
    }
    return x;
}

int isinf(double x) {
    union gs_double_bits u = {x};
    return (u.bits & 0x7fffffffffffffffull) == 0x7ff0000000000000ull;
}

int isnan(double x) {
    union gs_double_bits u = {x};
    unsigned long long bits = u.bits & 0x7fffffffffffffffull;
    return bits > 0x7ff0000000000000ull;
}
