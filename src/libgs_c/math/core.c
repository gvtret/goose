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

double floor(double x) {
    long long i = (long long)x;
    if ((double)i > x) {
        i--;
    }
    return (double)i;
}

float floorf(float x) {
    return (float)floor((double)x);
}

double ceil(double x) {
    long long i = (long long)x;
    if ((double)i < x) {
        i++;
    }
    return (double)i;
}

float ceilf(float x) {
    return (float)ceil((double)x);
}

double trunc(double x) {
    return (double)(long long)x;
}

float truncf(float x) {
    return (float)trunc((double)x);
}

double round(double x) {
    if (x >= 0.0) {
        return (double)(long long)(x + 0.5);
    }
    return (double)(long long)(x - 0.5);
}

float roundf(float x) {
    return (float)round((double)x);
}

double sqrt(double x) {
    double result;
    __asm__("sqrtsd %1, %0" : "=x"(result) : "x"(x));
    return result;
}

float sqrtf(float x) {
    float result;
    __asm__("sqrtss %1, %0" : "=x"(result) : "x"(x));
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
