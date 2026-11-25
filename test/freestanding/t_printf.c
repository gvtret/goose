#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    char b[128];
    snprintf(b, sizeof b, "%d %u %x %o %c %s", -7, 7u, 0x2au, 36u, 'z', "q");
    if (strcmp(b, "-7 7 2a 44 z q")) {
        return 1;
    }
    snprintf(b, sizeof b, "%lld %llu %ld", -9000000000LL, 9000000000ULL,
             123456789L);
    if (strcmp(b, "-9000000000 9000000000 123456789")) {
        return 2;
    }
    snprintf(b, sizeof b, "%.*s", 3, "abcdef");
    if (strcmp(b, "abc")) {
        return 3;
    }
    if (snprintf(0, 0, "%s", "abc") != 3) {
        return 4;
    }
    snprintf(b, sizeof b, "%.2f", 3.14159);
    if (strcmp(b, "3.14")) {
        return 5;
    }
    snprintf(b, sizeof b, "%+06d|%8.3f", 42, 3.14159);
    if (strcmp(b, "+00042|   3.142")) {
        return 6;
    }
    snprintf(b, sizeof b, "%p", (void *)0x1234);
    if (strcmp(b, "0x1234")) {
        return 7;
    }
    snprintf(b, sizeof b, "%e", 1000.0);
    if (strcmp(b, "1.000000e+03")) {
        return 8;
    }
    /* The precision's zeros are streamed, not buffered: %.10000d used to
       overrun a 64-byte array, and %.*d of 64 did too. */
    static char padded[10001];
    if (snprintf(padded, sizeof padded, "%.*d", 10000, 1) != 10000 ||
        padded[0] != '0' || padded[9998] != '0' || padded[9999] != '1' ||
        padded[10000] != 0) {
        return 9;
    }
    if (snprintf(0, 0, "%.*d", 63, 1) != 63) {
        return 10;
    }
    if (snprintf(0, 0, "%.*d", 64, 1) != 64) {
        return 11;
    }
    if (snprintf(b, sizeof b, "%.*d", 100, 1) != 100 || b[0] != '0' ||
        b[99] != '1' || b[100] != 0) {
        return 12;
    }
    /* Non-finite values: "inf"/"nan" with the sign and the width, not a
       conversion loop or a garbage integer. */
    snprintf(b, sizeof b, "%f|%e|%g", INFINITY, INFINITY, INFINITY);
    if (strcmp(b, "inf|inf|inf")) {
        return 13;
    }
    snprintf(b, sizeof b, "%f|%e|%g", -INFINITY, -INFINITY, -INFINITY);
    if (strcmp(b, "-inf|-inf|-inf")) {
        return 14;
    }
    snprintf(b, sizeof b, "%f|%e|%g", NAN, NAN, NAN);
    if (strcmp(b, "nan|nan|nan")) {
        return 15;
    }
    snprintf(b, sizeof b, "%8.2f", INFINITY);
    if (strcmp(b, "     inf")) {
        return 16;
    }
    /* Large finite values: 1e300 has 309 digits (301 of them before the
       decimal point) and 2^64 is exactly representable. */
    static char huge[320];
    if (snprintf(huge, sizeof huge, "%f", 1e300) != 308 || huge[0] != '1' ||
        strcmp(huge + 301, ".000000")) {
        return 17;
    }
    snprintf(b, sizeof b, "%e|%g", 1e300, 1e300);
    char *bar = strchr(b, '|');
    if (b[0] != '1' || !bar || !strstr(bar, "e+300")) {
        return 18;
    }
    if (snprintf(b, sizeof b, "%f", 18446744073709551616.0) != 27 ||
        strcmp(b, "18446744073709551616.000000")) {
        return 19;
    }
    /* %.17g and %.18g of magnitudes in [1e-4, 1e-2) derive an f-precision
       of 19..21 from the exponent. It must be clamped to 18 before
       pow10i and the unsigned conversions: 10^20 and 10^21 do not fit
       unsigned long long, and the digit loop used to divide by zero. */
    snprintf(b, sizeof b, "%.17g", 0.0005);
    if (strcmp(b, "0.000500000000000000")) {
        return 20;
    }
    snprintf(b, sizeof b, "%.18g", 0.0005);
    if (strcmp(b, "0.000500000000000000")) {
        return 21;
    }
    snprintf(b, sizeof b, "%.17g", 0.0012345678901234567);
    if (strcmp(b, "0.001234567890123457")) {
        return 22;
    }
    snprintf(b, sizeof b, "%.18g", 0.0012345678901234567);
    if (strcmp(b, "0.001234567890123457")) {
        return 23;
    }
    snprintf(b, sizeof b, "%.17g", 0.00987654321098765);
    if (strcmp(b, "0.009876543210987650")) {
        return 24;
    }
    snprintf(b, sizeof b, "%.18g", 0.00987654321098765);
    if (strcmp(b, "0.009876543210987650")) {
        return 25;
    }
    printf("ok printf\n");
    return 0;
}
