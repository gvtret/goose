#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/*
 * Semantics and page-safety tests for the memory and string routines.
 *
 * The sweeps below run every length and offset the implementations care
 * about: the x86-64 fast paths switch between 64-byte blocks, 16-byte
 * blocks and a byte tail, and between a byte prologue and aligned vector
 * loads, so a length boundary or an alignment phase that the masks or
 * the loop bounds get wrong shows up as a wrong byte or a fault here.
 */

/* Room for 128 bytes at a destination offset of up to 15 plus a canary
 * margin on both sides. */
#define SCRATCH 512
#define TEXT_MAX 4096

/* 0xAA/0x55 byte checkerboard whose colour also inverts every 16 bytes.
 * A plain one-bit checkerboard survives a shift by two bytes; with the
 * per-block inversion every nonzero shift up to 32 changes at least one
 * copied byte, so a misplaced copy cannot pass unnoticed. */
static unsigned char pattern(size_t i) {
    unsigned char v = (i & 1) ? 0xAA : 0x55;
    if ((i >> 4) & 1) {
        v = (unsigned char)~v;
    }
    return v;
}

static unsigned char src[SCRATCH] __attribute__((aligned(16)));
static unsigned char dst[SCRATCH] __attribute__((aligned(16)));
static unsigned char src2[SCRATCH] __attribute__((aligned(16)));
static unsigned char exp_buf[SCRATCH] __attribute__((aligned(16)));
static char text[TEXT_MAX + 64] __attribute__((aligned(16)));

/* Buffers for the large-length sweep: 4097 bytes at an offset of 15 plus
 * one sentinel byte. */
#define BIGBUF (TEXT_MAX + 64)
static unsigned char big_src[BIGBUF] __attribute__((aligned(16)));
static unsigned char big_dst[BIGBUF] __attribute__((aligned(16)));
static unsigned char big_exp[BIGBUF] __attribute__((aligned(16)));

static void fill_pattern(unsigned char *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        p[i] = pattern(i);
    }
}

static void fill_value(unsigned char *p, size_t n, unsigned char v) {
    for (size_t i = 0; i < n; i++) {
        p[i] = v;
    }
}

/* p[0..n) equals q[0..n), byte for byte. */
static int same_bytes(const void *p, const void *q, size_t n) {
    const unsigned char *a = (const unsigned char *)p;
    const unsigned char *b = (const unsigned char *)q;
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

/* p[0..n) is filled with v. */
static int filled(const void *p, size_t n, unsigned char v) {
    const unsigned char *a = (const unsigned char *)p;
    for (size_t i = 0; i < n; i++) {
        if (a[i] != v) {
            return 0;
        }
    }
    return 1;
}

/* p[0..n) equals pattern(base), pattern(base + 1), ...; base is the
 * index the byte had in the buffer before the call under test wrote to
 * it, which is what lets a check cover a sub-range of a filled buffer. */
static int same_pattern(const void *p, size_t n, size_t base) {
    const unsigned char *a = (const unsigned char *)p;
    for (size_t i = 0; i < n; i++) {
        if (a[i] != pattern(base + i)) {
            return 0;
        }
    }
    return 1;
}

/* Lengths 0..128 with independent source and destination offsets: the
 * copy must match, must not write outside [doff, doff + n), and must
 * return the destination it was given. */
static int memcpy_sweep(void) {
    fill_pattern(src, SCRATCH);
    for (size_t n = 0; n <= 128; n++) {
        for (size_t doff = 0; doff <= 15; doff++) {
            for (size_t soff = 0; soff <= 15; soff++) {
                fill_value(dst, SCRATCH, 0x5A);
                if (memcpy(dst + doff, src + soff, n) != dst + doff) {
                    return 1;
                }
                if (!same_bytes(dst + doff, src + soff, n)) {
                    return 1;
                }
                if (!filled(dst, doff, 0x5A)) {
                    return 1;
                }
                if (!filled(dst + doff + n, SCRATCH - doff - n, 0x5A)) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* The same sweep through memmove on two separate buffers, where no
 * overlap exists and the forward copy is the only allowed direction. */
static int memmove_sweep(void) {
    fill_pattern(src, SCRATCH);
    for (size_t n = 0; n <= 128; n++) {
        for (size_t doff = 0; doff <= 15; doff++) {
            for (size_t soff = 0; soff <= 15; soff++) {
                fill_value(dst, SCRATCH, 0x5A);
                if (memmove(dst + doff, src + soff, n) != dst + doff) {
                    return 1;
                }
                if (!same_bytes(dst + doff, src + soff, n)) {
                    return 1;
                }
                if (!filled(dst, doff, 0x5A)) {
                    return 1;
                }
                if (!filled(dst + doff + n, SCRATCH - doff - n, 0x5A)) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

/*
 * Every overlap distance from 1 to 32 in both directions, for every
 * length 0..128: dst above src (the copy has to run backwards) and dst
 * below src (the tail of the source is moved first). The expected bytes
 * are saved before the call, and everything outside the written range
 * must still hold the original pattern, which catches a copy that
 * spills a block past the requested range.
 */
static int memmove_overlap_sweep(void) {
    for (size_t n = 0; n <= 128; n++) {
        for (size_t dist = 1; dist <= 32; dist++) {
            /* Forward overlap: dst = buf + dist, src = buf. */
            fill_pattern(dst, SCRATCH);
            for (size_t i = 0; i < n; i++) {
                exp_buf[i] = dst[i];
            }
            if (memmove(dst + dist, dst, n) != dst + dist) {
                return 1;
            }
            if (!same_bytes(dst + dist, exp_buf, n)) {
                return 1;
            }
            if (!same_pattern(dst, dist, 0)) {
                return 1;
            }
            if (!same_pattern(dst + dist + n, SCRATCH - dist - n,
                              dist + n)) {
                return 1;
            }

            /* Backward overlap: dst = buf, src = buf + dist. */
            fill_pattern(dst, SCRATCH);
            for (size_t i = 0; i < n; i++) {
                exp_buf[i] = dst[dist + i];
            }
            if (memmove(dst, dst + dist, n) != dst) {
                return 1;
            }
            if (!same_bytes(dst, exp_buf, n)) {
                return 1;
            }
            if (!same_pattern(dst + n, SCRATCH - n, n)) {
                return 1;
            }
        }
    }
    return 0;
}

/* Lengths 0..128, offsets 0..15, several fill bytes including the
 * canary value itself: the filled range holds only the low byte of the
 * value, and nothing outside it is written. */
static int memset_sweep(void) {
    static const unsigned char values[] = {0x00, 0x5A, 0xFF, 0x7F, 0x80, 0xAB};
    for (size_t t = 0; t < sizeof values / sizeof values[0]; t++) {
        unsigned char v = values[t];
        for (size_t n = 0; n <= 128; n++) {
            for (size_t off = 0; off <= 15; off++) {
                fill_value(dst, SCRATCH, 0x5A);
                if (memset(dst + off, v, n) != dst + off) {
                    return 1;
                }
                if (!filled(dst + off, n, v)) {
                    return 1;
                }
                if (!filled(dst, off, 0x5A)) {
                    return 1;
                }
                if (!filled(dst + off + n, SCRATCH - off - n, 0x5A)) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Equal buffers compare equal at every length and offset; a difference
 * in the last byte of the range is found with the right sign, which is
 * the case the 16-byte block and 8-byte word paths have to fall back on
 * the byte order of memory for. */
static int memcmp_sweep(void) {
    for (size_t n = 0; n <= 128; n++) {
        for (size_t off = 0; off <= 15; off++) {
            fill_pattern(src, SCRATCH);
            fill_pattern(src2, SCRATCH);
            if (memcmp(src + off, src2 + off, n) != 0) {
                return 1;
            }
            if (n == 0) {
                continue;
            }
            src2[off + n - 1] = (unsigned char)(src2[off + n - 1] ^ 0x01);
            int r = memcmp(src + off, src2 + off, n);
            if (r == 0) {
                return 1;
            }
            if ((r < 0) != (src[off + n - 1] < src2[off + n - 1])) {
                return 1;
            }
        }
    }
    return 0;
}

/* The match is placed at the first, middle and last byte of the range,
 * and an absent value, the NUL byte and a zero length all return NULL;
 * the source offsets 0..15 cover every alignment phase of the vector
 * prologue. */
static int memchr_sweep(void) {
    for (size_t n = 0; n <= 128; n++) {
        for (size_t off = 0; off <= 15; off++) {
            fill_value(dst, SCRATCH, 0x71);
            if (memchr(dst + off, 0x71, n) != (n ? dst + off : 0)) {
                return 1;
            }
            if (memchr(dst + off, 0x00, n) != 0) {
                return 1;
            }
            if (memchr(dst + off, 0x72, n) != 0) {
                return 1;
            }
            if (n == 0) {
                continue;
            }
            static const size_t picks[] = {0, 1, 7, 8, 15, 16, 17};
            for (size_t t = 0; t < sizeof picks / sizeof picks[0]; t++) {
                size_t k = picks[t];
                if (k >= n) {
                    continue;
                }
                dst[off + k] = 0x7A;
                if (memchr(dst + off, 0x7A, n) != dst + off + k) {
                    return 1;
                }
                dst[off + k] = 0x71;
            }
            dst[off + n - 1] = 0x7A;
            if (memchr(dst + off, 0x7A, n) != dst + off + n - 1) {
                return 1;
            }
            dst[off + n - 1] = 0x71;
        }
    }
    return 0;
}

/* Lengths 0..64 with a start pointer at every alignment phase, then a
 * 4096-byte string, also at every phase: the aligned scan has to stop at
 * the NUL and never look further. */
static int strlen_sweep(void) {
    for (size_t n = 0; n <= 64; n++) {
        for (size_t off = 0; off <= 15; off++) {
            fill_value((unsigned char *)text, TEXT_MAX + 64, 'x');
            text[off + n] = 0;
            if (strlen(text + off) != n) {
                return 1;
            }
        }
    }
    for (size_t off = 0; off <= 15; off++) {
        fill_value((unsigned char *)text, TEXT_MAX + 64, 'x');
        text[off + TEXT_MAX] = 0;
        if (strlen(text + off) != TEXT_MAX) {
            return 1;
        }
    }
    return 0;
}

/* One differing byte at every position, including the last: the result
 * must be nonzero and its sign must follow the unsigned comparison of
 * that byte, in both directions. */
static int memcmp_positions(void) {
    for (size_t n = 1; n <= 128; n++) {
        for (size_t k = 0; k < n; k++) {
            fill_value(src, n, 0x33);
            fill_value(src2, n, 0x33);
            if (memcmp(src, src2, n) != 0) {
                return 1;
            }
            src[k] = 0x10;
            src2[k] = 0x20;
            int r = memcmp(src, src2, n);
            if (r >= 0) {
                return 1;
            }
            r = memcmp(src2, src, n);
            if (r <= 0) {
                return 1;
            }
            src[k] = 0x33;
            src2[k] = 0x33;
            if (memcmp(src, src2, n) != 0) {
                return 1;
            }
        }
    }
    return 0;
}

/* The searched byte at the first, middle and last position of every
 * length, plus the absent case and the zero length. */
static int memchr_positions(void) {
    for (size_t n = 1; n <= 128; n++) {
        fill_value(dst, SCRATCH, 0x71);
        if (memchr(dst, 'q', n) != dst) {
            return 1;
        }
        if (memchr(dst, 'Z', n) != 0) {
            return 1;
        }
        size_t spots[] = {0, n / 2, n - 1};
        for (size_t t = 0; t < sizeof spots / sizeof spots[0]; t++) {
            dst[spots[t]] = 'Z';
            if (memchr(dst, 'Z', n) != dst + spots[t]) {
                return 1;
            }
            dst[spots[t]] = 'q';
        }
    }
    if (memchr(dst, 'q', 0) != 0) {
        return 1;
    }
    return 0;
}

/*
 * Lengths that walk every bulk path: the wide 128-byte loop, the 64-byte
 * step and the 16-byte loop, at both ends of each size class. Each copy
 * is bracketed by a sentinel byte and the whole destination buffer is a
 * sentinel before the call, so a block written past n shows up as a
 * changed byte; a block read past the end of a mapping shows up in
 * guard_page instead.
 */
static int large_sweep(void) {
    static const size_t lens[] = {
        128, 129, 143, 144, 145, 190, 191, 192, 255, 256, 257, 300,
        383, 384, 385, 511, 512, 513, 1023, 1024, 1025, 4095, 4096, 4097
    };
    fill_pattern(big_src, BIGBUF);
    for (size_t t = 0; t < sizeof lens / sizeof lens[0]; t++) {
        size_t n = lens[t];
        for (size_t off = 0; off <= 15; off += 15) {
            /* memcpy, then memmove on two separate buffers. */
            fill_value(big_dst, BIGBUF, 0x5A);
            if (memcpy(big_dst + off, big_src + off, n) != big_dst + off) {
                return 1;
            }
            if (!same_bytes(big_dst + off, big_src + off, n)) {
                return 1;
            }
            if (!filled(big_dst, off, 0x5A) || big_dst[off + n] != 0x5A) {
                return 1;
            }
            fill_value(big_dst, BIGBUF, 0x5A);
            if (memmove(big_dst + off, big_src + off, n) != big_dst + off) {
                return 1;
            }
            if (!same_bytes(big_dst + off, big_src + off, n)) {
                return 1;
            }
            if (!filled(big_dst, off, 0x5A) || big_dst[off + n] != 0x5A) {
                return 1;
            }
            /* memset. */
            fill_value(big_dst, BIGBUF, 0x5A);
            if (memset(big_dst + off, 0xA7, n) != big_dst + off) {
                return 1;
            }
            if (!filled(big_dst + off, n, 0xA7)) {
                return 1;
            }
            if (!filled(big_dst, off, 0x5A) || big_dst[off + n] != 0x5A) {
                return 1;
            }
            /* memmove with the destination 40 bytes above the source: the
             * backward path, at a distance that is not a block multiple. */
            fill_pattern(big_dst, BIGBUF);
            for (size_t i = 0; i < n; i++) {
                big_exp[i] = big_dst[i];
            }
            if (memmove(big_dst + 40, big_dst, n) != big_dst + 40) {
                return 1;
            }
            if (!same_bytes(big_dst + 40, big_exp, n)) {
                return 1;
            }
            if (!same_pattern(big_dst, 40, 0)) {
                return 1;
            }
            /* memcmp: equal, differing in the last byte, differing in the
             * first. */
            if (memcpy(big_dst, big_src, BIGBUF) != big_dst) {
                return 1;
            }
            if (memcmp(big_src + off, big_dst + off, n) != 0) {
                return 1;
            }
            big_dst[off + n - 1] = (unsigned char)(big_dst[off + n - 1] ^ 0x01);
            if (memcmp(big_src + off, big_dst + off, n) == 0) {
                return 1;
            }
            big_dst[off + n - 1] = big_src[off + n - 1];
            big_dst[off] = 0x5E;
            if (memcmp(big_src + off, big_dst + off, n) == 0) {
                return 1;
            }
            big_dst[off] = big_src[off];
            /* memchr: the match in the last byte, then an absent byte. */
            if (memchr(big_src + off, 0x5E, n) != 0) {
                return 1;
            }
            big_src[off + n - 1] = 0x5E;
            if (memchr(big_src + off, 0x5E, n) != big_src + off + n - 1) {
                return 1;
            }
            big_src[off + n - 1] = pattern(off + n - 1);
        }
    }
    return 0;
}

/*
 * Page safety. Three pages are mapped and the middle one is made
 * PROT_NONE, so a read that crosses the end of the first page, or starts
 * before the third, faults. A string whose NUL is the last byte of the
 * first page is then scanned by strlen and memchr: the alignment prologue
 * has to stop at the NUL before a vector load can reach the guard page.
 * memcmp compares the two data pages across the guard page, so a block
 * read rounded up past n faults instead of quietly returning 0. The
 * zero-length calls pass pointers that already point at the guard page,
 * so a routine that dereferences before checking n faults instead of
 * passing.
 */
static int guard_page(void) {
    long psize = sysconf(_SC_PAGESIZE);
    if (psize < 4096) {
        return 1;
    }
    size_t pg = (size_t)psize;
    char *base = (char *)mmap(0, 3 * pg, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        return 1;
    }
    if (mprotect(base + pg, pg, PROT_NONE) != 0) {
        munmap(base, 3 * pg);
        return 1;
    }

    int rc = 0;
    static const size_t lens[] = {0, 1, 2, 3, 7, 8, 9, 15, 16, 17,
                                  31, 32, 33, 63, 64, 65, 127, 128,
                                  255, 1000, 4095};
    for (size_t t = 0; t < sizeof lens / sizeof lens[0] && !rc; t++) {
        size_t n = lens[t];
        if (n >= pg) {
            continue;
        }
        char *s = base + pg - 1 - n;
        fill_value((unsigned char *)s, n, 'q');
        s[n] = 0;
        if (strlen(s) != n) {
            rc = 1;
        } else if (memchr(s, 0, n + 1) != s + n) {
            rc = 1;
        } else if (memchr(s, 'Q', n + 1) != 0) {
            rc = 1;
        } else if (n > 0 && memchr(s, 'q', n) != s) {
            rc = 1;
        } else if (n > 0) {
            s[n - 1] = 'Z';
            if (memchr(s, 'Z', n) != s + n - 1) {
                rc = 1;
            }
            s[n - 1] = 'q';
        }
    }

    /* The whole page as one string: the longest scan a single page can
     * hold, with the NUL in the very last byte. */
    if (!rc && pg > 1) {
        char *s = base;
        fill_value((unsigned char *)s, pg - 1, 'q');
        s[pg - 1] = 0;
        if (strlen(s) != pg - 1) {
            rc = 1;
        } else if (memchr(s, 0, pg) != s + pg - 1) {
            rc = 1;
        }
    }

    /* A range that ends exactly at the page end and holds no match: a
     * load rounded up to a full vector would read the guard page. */
    if (!rc && pg >= 16) {
        char *s = base;
        fill_value((unsigned char *)s, pg, 'q');
        if (memchr(s, 'Q', pg) != 0) {
            rc = 1;
        } else if (memchr(s + pg - 1, 'Q', 1) != 0) {
            rc = 1;
        }
    }

    /* memcmp with both ranges ending at a guard page: one overread on
     * either side faults. The second range lives on the page above the
     * guard, so its own end is the end of the mapping. */
    if (!rc) {
        char *lo = base;
        char *hi = base + 2 * pg;
        fill_value((unsigned char *)lo, pg, 'q');
        fill_value((unsigned char *)hi, pg, 'q');
        if (memcmp(lo, hi, pg) != 0) {
            rc = 1;
        } else {
            /* lo is below hi at the last byte, so the result must be
             * negative, and above it at the first byte, so it must be
             * positive. */
            hi[pg - 1] = 'r';
            if (memcmp(lo, hi, pg) >= 0) {
                rc = 1;
            }
            hi[pg - 1] = 'q';
            hi[0] = 'p';
            if (memcmp(lo, hi, pg) <= 0) {
                rc = 1;
            }
            hi[0] = 'q';
            if (memcmp(lo, hi, pg) != 0) {
                rc = 1;
            }
        }
    }

    /* n == 0 with both pointers inside the guard page. */
    if (!rc) {
        char *bad = base + pg;
        if (memcpy(bad, bad, 0) != bad) {
            rc = 1;
        } else if (memmove(bad, bad, 0) != bad) {
            rc = 1;
        } else if (memset(bad, 0, 0) != bad) {
            rc = 1;
        } else if (memcmp(bad, bad, 0) != 0) {
            rc = 1;
        } else if (memchr(bad, 'a', 0) != 0) {
            rc = 1;
        }
    }

    if (munmap(base, 3 * pg) != 0) {
        rc = 1;
    }
    return rc;
}

int main(void) {
    void *p = malloc(24);
    if (!p || ((unsigned long)p & 15)) {
        return 1;
    }
    for (int i = 0; i < 24; i++) {
        ((char *)p)[i] = 0;
    }
    char *q = realloc(p, 64);
    if (!q) {
        return 2;
    }
    char *z = calloc(8, 8);
    if (!z || z[63] != 0) {
        return 3;
    }
    free(q);
    free(z);

    char b[32];
    memcpy(b, "abc", 4);
    if (strcmp(b, "abc") || strlen(b) != 3) {
        return 4;
    }
    memmove(b + 1, b, 4);
    if (strcmp(b, "aabc")) {
        return 5;
    }

    void *r = mmap(0, 4096, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (r == MAP_FAILED) {
        return 6;
    }
    *(int *)r = 7;
    if (mprotect(r, 4096, PROT_READ)) {
        return 7;
    }
    if (munmap(r, 4096)) {
        return 8;
    }

    if (memcpy_sweep()) {
        return 9;
    }
    if (memmove_sweep()) {
        return 10;
    }
    if (memmove_overlap_sweep()) {
        return 11;
    }
    if (memset_sweep()) {
        return 12;
    }
    if (memcmp_sweep()) {
        return 13;
    }
    if (memchr_sweep()) {
        return 14;
    }
    if (strlen_sweep()) {
        return 15;
    }
    if (memcmp_positions()) {
        return 16;
    }
    if (memchr_positions()) {
        return 17;
    }
    if (guard_page()) {
        return 18;
    }
    if (large_sweep()) {
        return 19;
    }

    write(1, "ok mem\n", 7);
    return 0;
}
