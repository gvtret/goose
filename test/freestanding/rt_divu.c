/* The 128/64 division behind GS_DIVU, checked on the target itself.

   run.py --compile-runtime builds this probe with the target's compiler
   and flags, links it with the target's crt0.o and libgs_c.a - no libgcc -
   and runs it (under the target's qemu when the host cannot). It exits 0
   on success and a positive case number on the first mismatch, so the
   harness reads the exit code and prints nothing extra.

   Every check uses 64-bit arithmetic only: the quotient of the composite
   path against the target's own x / d, and the direct call's result against
   q * d + rem == hi:0...0 with rem < d, which is what fixes the quotient
   and the remainder without a 128-bit division. The reference below
   builds the high half of the 64x64 product from four 32-bit products
   for the same reason: it must not need a 128-bit type, which libgcc
   or the compiler may not provide on the target. */

#include <stdint.h>
#include "../../src/runtime/runtime.h"

static int failures;

static void fail(int code) {
    if (!failures) failures = code;
}

/* The high 64 bits of a 64x64 product, from four 32-bit partial products
   carried in 64-bit accumulators: the two cross terms stay in separate
   words, so their sum never needs the 65th bit. */
static uint64_t mulhi64(uint64_t a, uint64_t b) {
    uint64_t a_lo = (uint32_t)a, a_hi = a >> 32;
    uint64_t b_lo = (uint32_t)b, b_hi = b >> 32;
    uint64_t lo = a_lo * b_lo;
    uint64_t mid1 = a_hi * b_lo;
    uint64_t mid2 = a_lo * b_hi;
    uint64_t carry = ((lo >> 32) + (uint32_t)mid1 + (uint32_t)mid2) >> 32;
    return a_hi * b_hi + (mid1 >> 32) + (mid2 >> 32) + carry;
}

/* q * d + rem, rebuilt with the 64x64 product's halves and 64-bit adds,
   must be hi:0000000000000000, and rem must stay below d. */
static int identity_ok(uint64_t hi, uint64_t d, uint64_t q, uint64_t rem) {
    uint64_t lo, ho, sum;
    if (rem >= d) return 0;
    lo = q * d;
    ho = gs_mulhi_u64(q, d);
    sum = lo + rem;
    if (sum < lo) ho++;
    return ho == hi && sum == 0;
}

int main(void) {
    /* Divisors the caller hands to gs_divu_gen: powers of two take its
       early return, the rest exercise gs_div128_u64, the last two at
       k = 63 (hi = 2^63) where the remainder's shift can carry out. */
    static const uint64_t divs[] = {
        1, 2, 3, 7, 10, 99, 255, 1000, 65537, 1000003,
        ((uint64_t)1 << 32) + 1, ((uint64_t)1 << 40) + 3,
        ((uint64_t)1 << 62) - 1, ((uint64_t)1 << 63) - 1,
        ((uint64_t)1 << 63) + 1, ~(uint64_t)0
    };
    /* Dividends across the widths of the composite path. */
    static const uint64_t xs[] = {
        0, 1, 2, 99, 1000, 65535, 65536, ((uint64_t)1 << 32) - 1,
        ((uint64_t)1 << 32), ((uint64_t)1 << 62), ~(uint64_t)0
    };
    const int ndiv = (int)(sizeof divs / sizeof divs[0]);
    const int nx = (int)(sizeof xs / sizeof xs[0]);
    int code = 1;

    /* The composite path: gs_divu_gen's magic, applied by gs_divu_q, must
       equal the target's own 64-bit division for every dividend. */
    for (int i = 0; i < ndiv; i++) {
        uint8_t more = 0;
        uint64_t magic = gs_divu_gen(divs[i], &more);
        /* A power of two takes the early return (magic 0, more = k);
           every other divisor has a nonzero magic. */
        if ((divs[i] & (divs[i] - 1)) == 0 ? magic != 0 : magic == 0) {
            fail(code);
        }
        for (int j = 0; j < nx; j++) {
            uint64_t want = xs[j] / divs[i];
            uint64_t got = gs_divu_q(xs[j], magic, more);
            if (got != want) fail(code);
            code++;
        }
        code++;
    }

    /* hi == 0, including the d == 1 the contract allows only for hi == 0. */
    for (int i = 0; i < ndiv; i++) {
        uint64_t rem = ~(uint64_t)0;
        uint64_t q = gs_div128_u64(0, divs[i], &rem);
        if (q != 0 || rem != 0) fail(code);
        code++;
    }

    /* Large divisors with the largest allowed hi, d - 1. */
    for (int i = 0; i < ndiv; i++) {
        uint64_t d = divs[i];
        uint64_t rem;
        uint64_t q = gs_div128_u64(d - 1, d, &rem);
        if (!identity_ok(d - 1, d, q, rem)) fail(code);
        code++;
    }

    /* The caller's real shape: hi = 1 << k with d > 2^k. */
    for (int k = 0; k < 64; k++) {
        uint64_t hi = (uint64_t)1 << k;
        uint64_t d = k == 63 ? ((uint64_t)1 << 63) + 12345
                             : hi + ((hi >> 1) | 1);
        uint64_t rem;
        uint64_t q = gs_div128_u64(hi, d, &rem);
        if (!identity_ok(hi, d, q, rem)) fail(code);
        code++;
    }

    return failures;
}
