/* Software square root for targets without an FPU or a hardware sqrt
 * instruction. Everything here is integer and bitwise work on the
 * IEEE-754 encoding, so the object needs no floating-point operator and
 * no libgcc soft-float helper (__adddf3, __mulsf3, __divdf3,
 * __floatdidf, __truncdfsf2, ...). math/core.c keeps the hardware
 * fsqrt/sqrtsd/sqrtss for x86-64 and aarch64 and is not in the RV32
 * bare set.
 *
 * Shape of the computation. A normalized positive finite x is written
 * x = m * 2^(E - F), where F is the significand width (52 fraction bits
 * for double, 23 for float), m in [2^F, 2^(F+1)) is the integer
 * significand and E is x's unbiased exponent. For an odd E the
 * significand is doubled and E decremented (x unchanged, E even), so m
 * then lies in [2^(F+1), 2^(F+2)) and represents 2 * (1.fraction).
 * The square root is r = sqrt(x) = (root / 2^F) * 2^floor(E/2), where
 * root = floor-or-rounded sqrt of the integer radicand m << F: that
 * radicand spans a 2-wide exponent window, so root always has its
 * leading 1 at bit F exactly, and its low F bits are the packed
 * fraction. The even bookkeeping exponent em = E - F (decremented again
 * for an odd E, which is why m is doubled) gives the result exponent
 * floor(E/2) = F/2 + em / 2 for both formats.
 *
 * Algorithm. Digit-by-digit restoring square root, two radicand bits per
 * step and one root bit per step. The radicand is m << F, but rather
 * than materializing a 104-bit (double) or 47-bit (float) integer the
 * loop pulls each bit pair from m directly; the pairs below m's own
 * range are the shift's zero bits. Both remainder and root stay in a
 * native 64-bit (double) or 32-bit (float) word: rem <= 2*root, root <
 * 2^(F+1).
 *
 * Rounding. After the last step rem = radicand - root^2 and the exact
 * root is root + d with 2*root*d + d^2 = rem, 0 <= d < 1. Hence d > 1/2
 * exactly when rem > root + 1/4, i.e. for integer rem when rem > root;
 * an exact tie would need rem = root + 1/4 and cannot occur. Round up
 * on rem > root and renormalize if that carry turned the significand
 * into 2.0.
 *
 * Special cases follow IEEE-754-2019: NaN in gives a quiet NaN out,
 * +Inf stays, any negative value (including -Inf) gives a qNaN, and
 * +-0 returns itself. Overflow and underflow cannot occur: the root of
 * a positive double is at most ~2^511 and at least 2^-537, both inside
 * the normal range; the guards below are defensive only. */

#include <stdint.h>

/* The IEEE encodings, read and written through unions so no
 * floating-point operator is emitted for the bit manipulation. */
typedef union {
    double f;
    uint64_t u;
} gs_dbits;

typedef union {
    float f;
    uint32_t u;
} gs_fbits;

double sqrt(double x) {
    gs_dbits in = {x};
    uint64_t bits = in.u;
    uint64_t sign = bits >> 63;
    uint64_t expf = (bits >> 52) & 0x7ffULL;
    uint64_t man = bits & 0x000fffffffffffffULL;

    if (expf == 0x7ffULL) {
        /* Inf and NaN: a NaN in, a quiet NaN out; +Inf stays. */
        if (man != 0 || sign) {
            gs_dbits nan = {.u = 0x7ff8000000000000ULL};
            return nan.f;
        }
        return x;
    }
    if (expf == 0 && man == 0) {
        /* +-0 returns itself. */
        return x;
    }
    if (sign) {
        /* Any negative finite value: qNaN. */
        gs_dbits nan = {.u = 0x7ff8000000000000ULL};
        return nan.f;
    }

    /* E is x's unbiased exponent and m its integer significand: a
     * subnormal starts at the smallest normal exponent and shifts up
     * until bit 52 is set, which keeps x = m * 2^(E - 52). */
    int e;
    uint64_t m;
    if (expf == 0) {
        e = -1022;
        m = man;
        while ((m & (1ULL << 52)) == 0) {
            m <<= 1;
            --e;
        }
    } else {
        e = (int)expf - 1023;
        m = man | (1ULL << 52);
    }
    /* Odd E would leave sqrt's exponent at a half-integer: double m and
     * decrement E, which keeps the value and the bookkeeping exponent
     * below even. */
    int em = e - 52;
    if (em & 1) {
        m <<= 1;
        --em;
    }

    /* Restoring square root of m << 52. Step p feeds radicand bits
     * (2p+1, 2p), which are m's bits (2p+1-52, 2p-52) while in range. */
    uint64_t rem = 0;
    uint64_t root = 0;
    for (int p = 52; p >= 0; --p) {
        unsigned pair = 0;
        int hi = 2 * p + 1 - 52;
        int lo = 2 * p - 52;
        if (hi >= 0) {
            pair |= (unsigned)((m >> hi) & 1) << 1;
        }
        if (lo >= 0) {
            pair |= (unsigned)((m >> lo) & 1);
        }
        rem = (rem << 2) | pair;
        root <<= 1;
        uint64_t trial = (root << 1) | 1;
        if (rem >= trial) {
            rem -= trial;
            root |= 1;
        }
    }
    /* Round to nearest; the exact tie cannot occur (see the header). */
    if (rem > root) {
        ++root;
    }

    /* 26 = 52/2 + 1; em is even, so the division is exact. */
    int re = 26 + em / 2;
    if (root >= (1ULL << 53)) {
        /* Rounding carried the significand to 2.0. */
        root >>= 1;
        ++re;
    }
    if (re > 1023) {
        gs_dbits inf = {.u = 0x7ff0000000000000ULL};
        return inf.f;
    }
    if (re < -1022) {
        gs_dbits zero = {.u = 0};
        return zero.f;
    }
    gs_dbits out;
    out.u = ((uint64_t)(re + 1023) << 52) | (root & 0x000fffffffffffffULL);
    return out.f;
}

float sqrtf(float x) {
    gs_fbits in = {x};
    uint32_t bits = in.u;
    uint32_t sign = bits >> 31;
    uint32_t expf = (bits >> 23) & 0xffU;
    uint32_t man = bits & 0x007fffffU;

    if (expf == 0xffU) {
        if (man != 0 || sign) {
            gs_fbits nan = {.u = 0x7fc00000U};
            return nan.f;
        }
        return x;
    }
    if (expf == 0 && man == 0) {
        return x;
    }
    if (sign) {
        gs_fbits nan = {.u = 0x7fc00000U};
        return nan.f;
    }

    /* Same decomposition as the double path; see the comment there. */
    int e;
    uint32_t m;
    if (expf == 0) {
        e = -126;
        m = man;
        while ((m & (1U << 23)) == 0) {
            m <<= 1;
            --e;
        }
    } else {
        e = (int)expf - 127;
        m = man | (1U << 23);
    }
    int em = e - 24;
    if (em & 1) {
        m <<= 1;
        --em;
    }

    /* Restoring square root of m << 23: 24 steps, a 24-bit root with its
     * leading 1 at bit 23, rem <= 2*root fits the word. */
    uint32_t rem = 0;
    uint32_t root = 0;
    for (int p = 23; p >= 0; --p) {
        unsigned pair = 0;
        int hi = 2 * p + 1 - 23;
        int lo = 2 * p - 23;
        if (hi >= 0) {
            pair |= (unsigned)((m >> hi) & 1) << 1;
        }
        if (lo >= 0) {
            pair |= (unsigned)((m >> lo) & 1);
        }
        rem = (rem << 2) | pair;
        root <<= 1;
        uint32_t trial = (root << 1) | 1;
        if (rem >= trial) {
            rem -= trial;
            root |= 1;
        }
    }
    if (rem > root) {
        ++root;
    }

    /* 12 = 23/2 + 1 (integer division), em even. */
    int re = 12 + em / 2;
    if (root >= (1U << 24)) {
        root >>= 1;
        ++re;
    }
    if (re > 127) {
        gs_fbits inf = {.u = 0x7f800000U};
        return inf.f;
    }
    if (re < -126) {
        gs_fbits zero = {.u = 0};
        return zero.f;
    }
    gs_fbits out;
    out.u = ((uint32_t)(re + 127) << 23) | (root & 0x007fffffU);
    return out.f;
}
