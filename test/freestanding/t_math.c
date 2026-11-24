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
    write(1, "ok math\n", 8);
    return 0;
}
