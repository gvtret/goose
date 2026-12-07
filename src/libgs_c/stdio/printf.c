#include <stdio.h>

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>

union gs_printf_double_bits {
    double value;
    unsigned long long bits;
};

struct sink {
    char *buf;
    size_t cap;
    size_t len;
    FILE *stream;
    int error;
};

static void put(struct sink *s, char c) {
    if (s->error) {
        return;
    }
    if (s->stream) {
        if (fputc(c, s->stream) == EOF) {
            s->error = 1;
        }
    } else if (s->len < s->cap) {
        s->buf[s->len] = c;
    }
    s->len++;
}

static void emit(struct sink *s, const char *text, size_t n) {
    for (size_t i = 0; i < n; i++) {
        put(s, text[i]);
    }
}

static void pad(struct sink *s, const char *text, size_t n, int width,
                int left, int zero, char sign) {
    int total = (int)n + (sign ? 1 : 0);
    int fill = width > total ? width - total : 0;
    if (left) {
        if (sign) {
            put(s, sign);
        }
        emit(s, text, n);
        for (int i = 0; i < fill; i++) {
            put(s, ' ');
        }
    } else if (zero) {
        if (sign) {
            put(s, sign);
        }
        for (int i = 0; i < fill; i++) {
            put(s, '0');
        }
        emit(s, text, n);
    } else {
        for (int i = 0; i < fill; i++) {
            put(s, ' ');
        }
        if (sign) {
            put(s, sign);
        }
        emit(s, text, n);
    }
}

static int digits(unsigned long long value, unsigned base, int upper,
                  char *out) {
    char tmp[64];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value) {
        unsigned digit = (unsigned)(value % base);
        tmp[n++] = (char)(digit < 10 ? '0' + digit
                                    : (upper ? 'A' : 'a') + digit - 10);
        value /= base;
    }
    for (int i = 0; i < n; i++) {
        out[i] = tmp[n - 1 - i];
    }
    return n;
}

static void format_int(struct sink *s, unsigned long long value, int base,
                       int upper, int width, int left, int zero, char sign,
                       int precision) {
    char text[64];
    int n = digits(value, (unsigned)base, upper, text);
    if (precision == 0 && value == 0) {
        n = 0;
    }
    /* The precision can be far larger than any local buffer (%.10000d), so
     * its zeros go through the sink and count towards the width instead
     * of being copied into a fixed-size array. */
    size_t zeros = precision > n ? (size_t)(precision - n) : 0;
    size_t total = (size_t)n + zeros + (sign ? 1u : 0u);
    size_t fill = width > 0 && (size_t)width > total ? (size_t)width - total
                                                     : 0;
    if (left) {
        if (sign) {
            put(s, sign);
        }
        for (size_t i = 0; i < zeros; i++) {
            put(s, '0');
        }
        emit(s, text, (size_t)n);
        for (size_t i = 0; i < fill; i++) {
            put(s, ' ');
        }
    } else if (zero && precision < 0) {
        /* A precision, even zero, turns off the zero flag in C. */
        if (sign) {
            put(s, sign);
        }
        for (size_t i = 0; i < fill; i++) {
            put(s, '0');
        }
        emit(s, text, (size_t)n);
    } else {
        for (size_t i = 0; i < fill; i++) {
            put(s, ' ');
        }
        if (sign) {
            put(s, sign);
        }
        for (size_t i = 0; i < zeros; i++) {
            put(s, '0');
        }
        emit(s, text, (size_t)n);
    }
}

static double pow10i(int n) {
    double result = 1.0;
    for (int i = 0; i < n; i++) {
        result *= 10.0;
    }
    return result;
}

/* Decimal digits of a finite, non-negative value's integral part. Values
 * below 2^64 convert to unsigned long long exactly; larger ones are
 * m * 2^e with the 53-bit mantissa m, which this doubles as a decimal
 * bignum so that no out-of-range integer conversion is made. */
static int integral_text(double value, char *out) {
    if (value < 18446744073709551616.0) {
        return digits((unsigned long long)value, 10, 0, out);
    }
    union gs_printf_double_bits u = {value};
    unsigned long long mantissa =
        (u.bits & 0x000fffffffffffffull) | 0x0010000000000000ull;
    int exponent = (int)((u.bits >> 52) & 0x7ff) - 1075;
    /* Least significant digit first; 309 digits cover the largest double. */
    char dec[400];
    int dn = 1;
    dec[0] = 0;
    for (int bit = 52; bit >= 0; bit--) {
        int carry = (int)((mantissa >> bit) & 1ull);
        for (int i = 0; i < dn; i++) {
            int v = dec[i] * 2 + carry;
            dec[i] = (char)(v % 10);
            carry = v / 10;
        }
        if (carry) {
            dec[dn++] = (char)carry;
        }
    }
    for (int i = 0; i < exponent; i++) {
        int carry = 0;
        for (int j = 0; j < dn; j++) {
            int v = dec[j] * 2 + carry;
            dec[j] = (char)(v % 10);
            carry = v / 10;
        }
        if (carry) {
            dec[dn++] = (char)carry;
        }
    }
    for (int i = 0; i < dn; i++) {
        out[i] = (char)('0' + dec[dn - 1 - i]);
    }
    return dn;
}

static void format_float(struct sink *s, double value, int precision,
                         char conversion, int width, int left, int zero,
                         int plus, int space) {
    union gs_printf_double_bits bits = {value};
    int negative = (int)(bits.bits >> 63);
    if (isinf(value) || isnan(value)) {
        /* C spells them out and keeps width and sign. The zero flag does
         * not apply to them, which is also what glibc does. */
        const char *word = isnan(value) ? "nan" : "inf";
        char sign = negative ? '-' : (plus ? '+' : (space ? ' ' : 0));
        pad(s, word, 3, width, left, 0, sign);
        return;
    }
    char sign = 0;
    if (negative) {
        sign = '-';
        value = -value;
    } else if (plus) {
        sign = '+';
    } else if (space) {
        sign = ' ';
    }
    if (precision < 0) {
        precision = 6;
    }
    if (precision > 18) {
        precision = 18;
    }

    if (conversion == 'g') {
        /* %g: %e for large or small exponents, %f otherwise. The
         * trailing-zero trimming of C is not done here. */
        int exponent = 0;
        if (value != 0.0) {
            double x = value;
            while (x >= 10.0 && exponent < 400) {
                x /= 10.0;
                exponent++;
            }
            while (x < 1.0 && exponent > -400) {
                x *= 10.0;
                exponent--;
            }
        }
        int p = precision == 0 ? 1 : precision;
        if (exponent < -4 || exponent >= p) {
            conversion = 'e';
            precision = p - 1;
        } else {
            conversion = 'f';
            precision = p - 1 - exponent;
            if (precision < 0) {
                precision = 0;
            }
            /* The clamp above was applied to the significant digits, but
             * this f-precision can exceed it: %.17g of 5e-4 needs 20
             * fraction digits. Clamp it before pow10i and the unsigned
             * conversions, which cannot hold 10^20 and would divide by
             * zero. */
            if (precision > 18) {
                precision = 18;
            }
        }
    }

    char text[384];
    int n = 0;
    if (conversion == 'f') {
        int big = value >= 18446744073709551616.0;
        if (big) {
            /* |x| >= 2^64 is integral: only its exact digits are needed. */
            n = integral_text(value, text);
            if (precision > 0) {
                text[n++] = '.';
                for (int i = 0; i < precision; i++) {
                    text[n++] = '0';
                }
            }
        } else {
            unsigned long long whole = (unsigned long long)value;
            double fraction = value - (double)whole;
            n = digits(whole, 10, 0, text);
            /* %.0f still rounds; only the fraction digits are optional. */
            double scale = pow10i(precision);
            unsigned long long frac =
                (unsigned long long)(fraction * scale + 0.5);
            if ((double)frac >= scale) {
                whole++;
                frac = 0;
                n = digits(whole, 10, 0, text);
            }
            if (precision > 0) {
                text[n++] = '.';
                unsigned long long divisor = (unsigned long long)scale / 10;
                for (int i = 0; i < precision; i++) {
                    unsigned digit = (unsigned)(frac / divisor % 10);
                    text[n++] = (char)('0' + digit);
                    if (divisor > 1) {
                        divisor /= 10;
                    }
                }
            }
        }
    } else {
        int exponent = 0;
        double x = value;
        if (x != 0.0) {
            while (x >= 10.0 && exponent < 400) {
                x /= 10.0;
                exponent++;
            }
            while (x < 1.0 && exponent > -400) {
                x *= 10.0;
                exponent--;
            }
        }
        double scale = pow10i(precision);
        unsigned long long mantissa =
            (unsigned long long)(x * scale + 0.5);
        if ((double)mantissa >= 10.0 * scale) {
            mantissa /= 10;
            exponent++;
        }
        text[n++] = (char)('0' + (unsigned)(mantissa / (unsigned long long)scale));
        if (precision > 0) {
            text[n++] = '.';
            unsigned long long divisor = (unsigned long long)scale / 10;
            for (int i = 0; i < precision; i++) {
                unsigned digit = (unsigned)(mantissa / divisor % 10);
                text[n++] = (char)('0' + digit);
                if (divisor > 1) {
                    divisor /= 10;
                }
            }
        }
        text[n++] = 'e';
        text[n++] = exponent < 0 ? '-' : '+';
        int e = exponent < 0 ? -exponent : exponent;
        if (e < 10) {
            text[n++] = '0';
        }
        char exp_text[16];
        int en = digits((unsigned long long)e, 10, 0, exp_text);
        for (int i = 0; i < en; i++) {
            text[n++] = exp_text[i];
        }
    }
    pad(s, text, (size_t)n, width, left, zero, sign);
}

static int format(struct sink *s, const char *fmt, va_list args) {
    while (*fmt && !s->error) {
        if (*fmt != '%') {
            put(s, *fmt++);
            continue;
        }
        fmt++;
        int left = 0, plus = 0, space = 0, alt = 0, zero = 0;
        for (;; fmt++) {
            if (*fmt == '-') {
                left = 1;
            } else if (*fmt == '+') {
                plus = 1;
            } else if (*fmt == ' ') {
                space = 1;
            } else if (*fmt == '#') {
                alt = 1;
            } else if (*fmt == '0') {
                zero = 1;
            } else {
                break;
            }
        }
        int width = 0;
        if (*fmt == '*') {
            width = va_arg(args, int);
            if (width < 0) {
                left = 1;
                width = -width;
            }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }
        }
        int precision = -1;
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            if (*fmt == '*') {
                precision = va_arg(args, int);
                if (precision < 0) {
                    precision = -1;
                }
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9') {
                    precision = precision * 10 + (*fmt - '0');
                    fmt++;
                }
            }
        }
        int length = 0; /* 0 int, 1 long, 2 long long, 3 size_t, 4 short, 5 char */
        if (*fmt == 'h') {
            fmt++;
            length = 4;
            if (*fmt == 'h') {
                fmt++;
                length = 5;
            }
        } else if (*fmt == 'l') {
            fmt++;
            length = 1;
            if (*fmt == 'l') {
                fmt++;
                length = 2;
            }
        } else if (*fmt == 'z') {
            fmt++;
            length = 3;
        }
        char conversion = *fmt ? *fmt++ : 0;
        switch (conversion) {
        case '%':
            put(s, '%');
            break;
        case 'd':
        case 'i': {
            long long value;
            if (length == 2) {
                value = va_arg(args, long long);
            } else if (length == 1 || length == 3) {
                value = va_arg(args, long);
            } else {
                value = va_arg(args, int);
                if (length == 4) {
                    value = (short)value;
                } else if (length == 5) {
                    value = (signed char)value;
                }
            }
            char sign = 0;
            unsigned long long magnitude;
            if (value < 0) {
                sign = '-';
                magnitude = (unsigned long long)(-value);
            } else {
                sign = plus ? '+' : (space ? ' ' : 0);
                magnitude = (unsigned long long)value;
            }
            format_int(s, magnitude, 10, 0, width, left, zero, sign, precision);
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o': {
            unsigned long long value;
            if (length == 2) {
                value = va_arg(args, unsigned long long);
            } else if (length == 1 || length == 3) {
                value = va_arg(args, unsigned long);
            } else {
                value = (unsigned)va_arg(args, int);
                if (length == 4) {
                    value = (unsigned short)value;
                } else if (length == 5) {
                    value = (unsigned char)value;
                }
            }
            if (alt && value != 0 && (conversion == 'x' || conversion == 'X')) {
                put(s, '0');
                put(s, conversion);
            }
            if (alt && value != 0 && conversion == 'o' && precision <= 0) {
                precision = 1;
            }
            int base = conversion == 'o' ? 8 : (conversion == 'u' ? 10 : 16);
            format_int(s, value, base, conversion == 'X', width, left, zero, 0,
                       precision);
            break;
        }
        case 'c': {
            char c = (char)va_arg(args, int);
            pad(s, &c, 1, width, left, 0, 0);
            break;
        }
        case 's': {
            const char *text = va_arg(args, const char *);
            if (!text) {
                text = "(null)";
            }
            size_t n = strlen(text);
            if (precision >= 0 && (size_t)precision < n) {
                n = (size_t)precision;
            }
            pad(s, text, n, width, left, 0, 0);
            break;
        }
        case 'p': {
            unsigned long long value = (unsigned long long)va_arg(args, void *);
            char text[64];
            text[0] = '0';
            text[1] = 'x';
            int n = 2;
            if (value == 0) {
                text[n++] = '0';
            } else {
                char hex[64];
                int hn = digits(value, 16, 0, hex);
                for (int i = 0; i < hn; i++) {
                    text[n++] = hex[i];
                }
            }
            pad(s, text, (size_t)n, width, left, 0, 0);
            break;
        }
        case 'n':
            /* %n stores the byte count emitted so far, the position in
             * the format's output: truncation does not lower it (glibc
             * reports 3 for a size-2 snprintf of "abc%n"), and the
             * call's return value stays the untruncated length. */
            if (length == 2 || length == 1) {
                long *target = va_arg(args, long *);
                if (target) {
                    *target = (long)s->len;
                }
            } else if (length == 4) {
                short *target = va_arg(args, short *);
                if (target) {
                    *target = (short)s->len;
                }
            } else if (length == 5) {
                signed char *target = va_arg(args, signed char *);
                if (target) {
                    *target = (signed char)s->len;
                }
            } else {
                int *target = va_arg(args, int *);
                if (target) {
                    *target = (int)s->len;
                }
            }
            break;
        case 'f':
        case 'e':
        case 'g':
            format_float(s, va_arg(args, double), precision, conversion, width,
                         left, zero, plus, space);
            break;
        default:
            put(s, '%');
            if (conversion) {
                put(s, conversion);
            }
            break;
        }
    }
    return s->error ? -1 : (int)s->len;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list args) {
    struct sink s = {buf, size, 0, 0, 0};
    int result = format(&s, fmt, args);
    if (size > 0) {
        size_t at = (size_t)result < size ? (size_t)result : size - 1;
        buf[at] = 0;
    }
    return result;
}

int vfprintf(FILE *stream, const char *fmt, va_list args) {
    struct sink s = {0, 0, 0, stream, 0};
    /* The whole call holds the stream lock (recursive, so fputc keeps
     * working): a call's output must not interleave with another thread's. */
    flockfile(stream);
    int result = format(&s, fmt, args);
    funlockfile(stream);
    return result;
}

int printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int result = vfprintf(stdout, fmt, args);
    va_end(args);
    return result;
}

int fprintf(FILE *stream, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int result = vfprintf(stream, fmt, args);
    va_end(args);
    return result;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int result = vsnprintf(buf, size, fmt, args);
    va_end(args);
    return result;
}
