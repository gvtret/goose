#include <stdlib.h>
#include <string.h>
#include <stdint.h>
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

/* Lengths 0..128, offsets 0..15, several fill bytes none of which is the
 * 0x5A background colour: the filled range holds only the low byte of
 * the value, and nothing outside it is written, so a store past n cannot
 * hide behind a byte that already matches the canary. */
static int memset_sweep(void) {
    static const unsigned char values[] = {0x00, 0xFF, 0x7F, 0x80, 0xAB};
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
 * step and the 16-byte loop, at both ends of each size class. Every
 * destination alignment phase 0..15 is covered, so a misaligned store
 * path shows up at the same lengths as an aligned one. Each copy is
 * bracketed by a sentinel byte and the whole destination buffer is a
 * sentinel before the call, so a block written past n shows up as a
 * changed byte; a block read past the end of a mapping shows up in
 * guard_page, which places the source and destination ends on an
 * unmapped page.
 */
static int large_sweep(void) {
    static const size_t lens[] = {
        128, 129, 143, 144, 145, 190, 191, 192, 255, 256, 257, 300,
        383, 384, 385, 511, 512, 513, 1023, 1024, 1025, 4095, 4096, 4097
    };
    fill_pattern(big_src, BIGBUF);
    for (size_t t = 0; t < sizeof lens / sizeof lens[0]; t++) {
        size_t n = lens[t];
        for (size_t off = 0; off <= 15; off++) {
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

#if defined(__linux__)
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
 *
 * The copies get the same treatment in both directions: a source that
 * ends on the guard page catches a read one byte past n, and a
 * destination that ends there catches a store one byte past n. The
 * lengths 16..4095 cover the 16-byte block path, the 64-byte step, the
 * 128-byte bulk loop and the byte tail; 15, 31 and 4093 leave 7, 15 and
 * 5 bytes behind the last 8-byte word in memcmp. Each direction is a
 * separate call, so a fault names the operation that caused it.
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

    /* Short memcmp lengths whose ranges also end on a page boundary: the
     * first range ends on the guard page, the second on the end of the
     * mapping. 15, 31 and 4093 leave 7, 15 and 5 bytes behind the last
     * 8-byte or 16-byte block, so a word read that ignores the remaining
     * count faults instead of quietly passing. Equality first, then a
     * difference in the last byte and in the first byte, sign checked. */
    static const size_t cmp_lens[] = {15, 31, 4093};
    for (size_t t = 0; t < sizeof cmp_lens / sizeof cmp_lens[0] && !rc;
         t++) {
        size_t n = cmp_lens[t];
        char *lo = base + pg - n;             /* ends on the guard page */
        char *hi = base + 3 * pg - n;         /* ends at the mapping end */
        fill_value((unsigned char *)lo, n, 'q');
        fill_value((unsigned char *)hi, n, 'q');
        if (memcmp(lo, hi, n) != 0) {
            rc = 1;
        } else {
            /* 'q' below 'r' at the last byte: negative; 'p' below 'q'
             * at the first: positive. */
            hi[n - 1] = 'r';
            if (memcmp(lo, hi, n) >= 0) {
                rc = 1;
            }
            hi[n - 1] = 'q';
            hi[0] = 'p';
            if (memcmp(lo, hi, n) <= 0) {
                rc = 1;
            }
            hi[0] = 'q';
            if (memcmp(lo, hi, n) != 0) {
                rc = 1;
            }
        }
    }

    /* memcpy, memmove and memset with the range ending exactly on the
     * guard page. A source-end call reads the last bytes of the first
     * page; a write-end call stores into them, so one byte touched past
     * n faults. One call per direction keeps the fault attributable.
     * memmove must cover both directions: the non-overlapping forward
     * copy from a guard-ending source, the forward write-end copy, and an
     * overlapping backward copy whose destination ends on the guard page
     * (a backward copy with a guard-ending source cannot exist, because
     * its store would already cross the page). */
    static const size_t end_lens[] = {16, 17, 63, 64, 65,
                                      127, 128, 129, 4095};
    for (size_t t = 0; t < sizeof end_lens / sizeof end_lens[0] && !rc;
         t++) {
        size_t n = end_lens[t];
        char *tail = base + pg - n;            /* ends on the guard page */
        char *above = base + 2 * pg;           /* n <= 4095 fits here */
        fill_pattern((unsigned char *)tail, n);
        fill_pattern((unsigned char *)above, n);
        if (memcpy(above, tail, n) != above) {
            /* Source ends on the guard page: an overread faults. */
            rc = 1;
        } else if (!same_bytes(above, tail, n)) {
            rc = 1;
        } else if (memcpy(tail, above, n) != tail) {
            /* Destination ends on the guard page: a store past n
             * faults. */
            rc = 1;
        } else if (!same_bytes(tail, above, n)) {
            rc = 1;
        } else if (n + n <= pg && memmove(base, tail, n) != base) {
            /* Forward, non-overlapping, source end on the guard page. */
            rc = 1;
        } else if (n + n <= pg && !same_bytes(base, tail, n)) {
            rc = 1;
        } else if (memmove(tail, above, n) != tail) {
            /* Forward write-end; memmove delegates this to memcpy. */
            rc = 1;
        } else if (!same_bytes(tail, above, n)) {
            rc = 1;
        } else {
            /* Backward overlap: destination ends on the guard page and
             * the source starts below it, so the copy has to run from
             * the end. The expected bytes are saved first because the
             * overlapping store overwrites part of the source. */
            size_t dist = (n + 8 <= pg) ? 8 : 1;
            char *src_mv = tail - dist;
            for (size_t i = 0; i < n; i++) {
                above[i] = src_mv[i];
            }
            if (memmove(tail, src_mv, n) != tail) {
                rc = 1;
            } else if (!same_bytes(tail, above, n)) {
                rc = 1;
            } else if (memset(tail, 0x7B, n) != tail) {
                rc = 1;
            } else if (!filled(tail, n, 0x7B)) {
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
#endif /* __linux__ */

/*
 * Allocator stress. A thousand blocks of 1..1024 bytes are allocated, every
 * byte of each is filled with a pattern that depends on the block index and
 * the offset, and the patterns are checked again after all allocations are
 * done: an overlapping pair of blocks, or a block handed out twice, would
 * have overwritten one of the two patterns. A sorted copy of the blocks
 * proves the non-overlap property a second way, from the addresses and the
 * requested sizes alone, without trusting the byte patterns.
 *
 * The free order is deliberately not the allocation order, the freed slots
 * are refilled with different sizes (so the class lists and the per-thread
 * cache are exercised both ways), and realloc and calloc run on blocks that
 * have already been through a full allocate/free cycle.
 */
#define STRESS_BLOCKS 1024

struct stress_slot {
    void *ptr;
    size_t size;
};

static struct stress_slot stress[STRESS_BLOCKS];
static struct stress_slot stress_sorted[STRESS_BLOCKS];

/* A deterministic generator: the test must reproduce the same mix on every
 * run and on both targets, so rand() is not an option. */
static unsigned stress_next(unsigned *state) {
    *state = *state * 1103515245u + 12345u;
    return *state >> 16;
}

static unsigned char stress_byte(size_t index, size_t offset, unsigned salt) {
    return (unsigned char)((index * 131u + offset * 7u + salt) & 0xFFu);
}

static void stress_fill(size_t index, unsigned salt) {
    unsigned char *p = stress[index].ptr;
    for (size_t i = 0; i < stress[index].size; i++) {
        p[i] = stress_byte(index, i, salt);
    }
}

static int stress_verify(size_t index, unsigned salt) {
    const unsigned char *p = stress[index].ptr;
    for (size_t i = 0; i < stress[index].size; i++) {
        if (p[i] != stress_byte(index, i, salt)) {
            return 1;
        }
    }
    return 0;
}

static int stress_slot_cmp(const void *a, const void *b) {
    const struct stress_slot *x = a;
    const struct stress_slot *y = b;
    if (x->ptr == y->ptr) {
        return 0;
    }
    return (uintptr_t)x->ptr < (uintptr_t)y->ptr ? -1 : 1;
}

/* Every pair of allocated blocks is disjoint: the next block starts at or
 * after the end of the requested bytes of the previous one. */
static int stress_disjoint(void) {
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        stress_sorted[i] = stress[i];
    }
    qsort(stress_sorted, STRESS_BLOCKS, sizeof stress_sorted[0],
          stress_slot_cmp);
    for (size_t i = 1; i < STRESS_BLOCKS; i++) {
        const unsigned char *lo = stress_sorted[i - 1].ptr;
        if (lo + stress_sorted[i - 1].size > (unsigned char *)stress_sorted[i].ptr) {
            return 1;
        }
    }
    return 0;
}

static int alloc_mixed_stress(void) {
    unsigned state = 20261129u;

    /* First round: every class is reachable from a random request. */
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        size_t size = 1u + stress_next(&state) % 1024u;
        void *p = malloc(size);
        if (!p || ((uintptr_t)p & 15u)) {
            return 1;
        }
        stress[i].ptr = p;
        stress[i].size = size;
        stress_fill(i, 0x5Au);
    }
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        if (stress_verify(i, 0x5Au)) {
            return 1;
        }
    }
    if (stress_disjoint()) {
        return 1;
    }

    /* Free in a different order: ascending even slots, then descending odd
     * ones, so the class lists get blocks from both ends of the sweep. */
    for (size_t i = 0; i < STRESS_BLOCKS; i += 2) {
        free(stress[i].ptr);
        stress[i].ptr = 0;
    }
    {
        size_t i = STRESS_BLOCKS - 1u;
        for (;;) {
            free(stress[i].ptr);
            stress[i].ptr = 0;
            if (i < 2u) {
                break;
            }
            i -= 2u;
        }
    }

    /* Second round: the same slots, sizes counted down, so the second
     * request of a slot rarely matches the class of the first. */
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        size_t size = (STRESS_BLOCKS - i) % 1024u + 1u;
        void *p = malloc(size);
        if (!p || ((uintptr_t)p & 15u)) {
            return 1;
        }
        stress[i].ptr = p;
        stress[i].size = size;
        stress_fill(i, 0xC3u);
    }
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        if (stress_verify(i, 0xC3u)) {
            return 1;
        }
    }
    if (stress_disjoint()) {
        return 1;
    }

    /* realloc on a block that went through a full cycle: a smaller request
     * stays in place and keeps its bytes, a bigger one moves and keeps the
     * bytes it had. */
    unsigned char *rp = malloc(512);
    if (!rp || ((uintptr_t)rp & 15u)) {
        return 1;
    }
    for (size_t i = 0; i < 512; i++) {
        rp[i] = (unsigned char)(i * 5u + 3u);
    }
    unsigned char *shrunk = realloc(rp, 200);
    if (shrunk != rp) {
        return 1;
    }
    for (size_t i = 0; i < 200; i++) {
        if (shrunk[i] != (unsigned char)(i * 5u + 3u)) {
            return 1;
        }
    }
    unsigned char *grown = realloc(shrunk, 2048u);
    if (!grown || ((uintptr_t)grown & 15u)) {
        return 1;
    }
    for (size_t i = 0; i < 200; i++) {
        if (grown[i] != (unsigned char)(i * 5u + 3u)) {
            return 1;
        }
    }
    free(grown);

    /* calloc on a recycled class block: the whole request is zero. */
    unsigned char *zero = calloc(64, 7);
    if (!zero || ((uintptr_t)zero & 15u)) {
        return 1;
    }
    for (size_t i = 0; i < 64u * 7u; i++) {
        if (zero[i] != 0) {
            return 1;
        }
    }
    free(zero);

    /* Third round: free everything, in allocation order this time, then ask
     * again for every size; a lost block would leave a stale pattern. */
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        free(stress[i].ptr);
        stress[i].ptr = 0;
    }
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        size_t size = 1u + stress_next(&state) % 4096u;
        void *p = malloc(size);
        if (!p || ((uintptr_t)p & 15u)) {
            return 1;
        }
        stress[i].ptr = p;
        stress[i].size = size;
        stress_fill(i, 0x3Cu);
    }
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        if (stress_verify(i, 0x3Cu)) {
            return 1;
        }
    }
    for (size_t i = 0; i < STRESS_BLOCKS; i++) {
        free(stress[i].ptr);
        stress[i].ptr = 0;
    }
    return 0;
}

/*
 * Sizes at and around every class edge, the first-first boundary and the
 * dedicated-mapping threshold: two live blocks of the same size must be
 * distinct 16-byte-aligned payloads, every requested byte writable, and
 * zero and overflow requests must follow the documented rules.
 */
static int alloc_size_edges(void) {
    static const size_t edges[] = {
        0, 1, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129,
        255, 256, 257, 511, 512, 513, 1023, 1024, 1025, 2047, 2048,
        2049, 4095, 4096, 4097, 8191, 8192, 65536, 400000, 524288,
        600000
    };

    for (size_t t = 0; t < sizeof edges / sizeof edges[0]; t++) {
        size_t size = edges[t];
        unsigned char *a = malloc(size);
        unsigned char *b = malloc(size);
        if (!a || !b || a == b) {
            return 1;
        }
        if (((uintptr_t)a & 15u) || ((uintptr_t)b & 15u)) {
            return 1;
        }
        for (size_t i = 0; i < size; i++) {
            a[i] = 0xC7;
            b[i] = 0x39;
        }
        for (size_t i = 0; i < size; i++) {
            if (a[i] != 0xC7 || b[i] != 0x39) {
                return 1;
            }
        }
        free(a);
        free(b);
    }

    /* malloc(0) gives a unique aligned block, free(NULL) is a no-op. */
    void *z0 = malloc(0);
    void *z1 = malloc(0);
    if (!z0 || !z1 || z0 == z1) {
        return 1;
    }
    if (((uintptr_t)z0 & 15u) || ((uintptr_t)z1 & 15u)) {
        return 1;
    }
    free(z0);
    free(z1);
    free(0);

    /* calloc overflow and a zero count: no block, no memset. */
    if (calloc((size_t)-1 / 2u + 1u, 2u) != 0) {
        return 1;
    }
    free(calloc(0, 5));
    return 0;
}

/*
 * realloc across the class edges: a request that fits the block's class
 * payload keeps the pointer, a request above it moves and preserves the old
 * bytes. The old bytes are written for the exact old request, which is never
 * more than the class payload, so a copy of the payload is a copy of them.
 */
/* The payload a fresh allocation of `from` can hold in place: the next
 * power of two above the rounded request for a class block, or the rounded
 * request itself on the first-fit/large path. This is a minimum, not an
 * exact capacity: above 4096 the first-fit path can hand back a larger
 * free block or a reused one, so callers must keep using it only as a
 * "fits in place" lower bound. */
static size_t realloc_cap(size_t from) {
    size_t payload = (from + 15u) & ~(size_t)15u;
    if (payload < 16u) {
        payload = 16u;
    }
    if (payload > 4096u) {
        return payload;
    }
    size_t cap = 16u;
    while (cap < payload) {
        cap <<= 1;
    }
    return cap;
}

static int alloc_realloc_classes(void) {
    static const size_t pairs[][2] = {
        {16, 16}, {16, 15}, {16, 17}, {17, 17}, {17, 20}, {17, 33},
        {32, 33}, {64, 1024}, {1024, 1000}, {1024, 1025},
        {1025, 2000}, {1025, 4096}, {4096, 4097}, {4097, 100}
    };

    for (size_t t = 0; t < sizeof pairs / sizeof pairs[0]; t++) {
        size_t from = pairs[t][0];
        size_t to = pairs[t][1];
        unsigned char *p = malloc(from);
        if (!p || ((uintptr_t)p & 15u)) {
            return 1;
        }
        for (size_t i = 0; i < from; i++) {
            p[i] = (unsigned char)(i * 3u + 1u);
        }
        int same = to <= realloc_cap(from);
        unsigned char *q = realloc(p, to);
        if (!q || ((uintptr_t)q & 15u)) {
            return 1;
        }
        if (same != (q == p)) {
            return 1;
        }
        size_t kept = from < to ? from : to;
        for (size_t i = 0; i < kept; i++) {
            if (q[i] != (unsigned char)(i * 3u + 1u)) {
                return 1;
            }
        }
        for (size_t i = kept; i < to; i++) {
            q[i] = 0xE1;
        }
        for (size_t i = kept; i < to; i++) {
            if (q[i] != 0xE1) {
                return 1;
            }
        }
        free(q);
    }
    return 0;
}

/*
 * The checks every target runs. They were part of the single main before
 * the windows split; reintroducing them here keeps the Linux and windows
 * fixtures on the same coverage (review C1: 14 sweep calls had been
 * dropped from the non-windows path). guard_page is the only mmap-based
 * check and is called on Linux only; the map/unmap probe itself stays in
 * the Linux main.
 */
static int common_main(void) {
    void *p = malloc(24);
    if (!p || ((uintptr_t)p & 15u)) {
        return 1;
    }
    for (int i = 0; i < 24; i++) {
        ((char *)p)[i] = 0;
    }
    char *q = realloc(p, 64);
    if (!q) {
        return 2;
    }
    /* calloc zeroes the whole request, not just its last byte. */
    unsigned char *z = calloc(8, 8);
    if (!z || ((uintptr_t)z & 15u)) {
        return 3;
    }
    for (size_t i = 0; i < 64u; i++) {
        if (z[i] != 0u) {
            return 3;
        }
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

    /* Above GS_CHUNK/2 (malloc.c:61) a block gets its own OS mapping
     * instead of being carved from a chunk, so gs_os_free receives a
     * non-chunk base. 512 KiB + 1 crosses that threshold; the big sizes
     * of alloc_size_edges cover the same path per-class. */
    void *big = malloc(512u * 1024u + 1u);
    if (!big || ((uintptr_t)big & 15)) {
        return 6;
    }
    for (size_t i = 0; i < 512u * 1024u + 1u; i += 4096u) {
        ((char *)big)[i] = 0x5E;
    }
    free(big);

    if (memcpy_sweep()) return 7;
    if (memmove_sweep()) return 8;
    if (memmove_overlap_sweep()) return 9;
    if (memset_sweep()) return 10;
    if (memcmp_sweep()) return 11;
    if (memchr_sweep()) return 12;
    if (strlen_sweep()) return 13;
    if (memcmp_positions()) return 14;
    if (memchr_positions()) return 15;
#if defined(__linux__)
    if (guard_page()) return 16;
#endif
    if (large_sweep()) return 17;
    if (alloc_mixed_stress()) return 18;
    if (alloc_size_edges()) return 19;
    if (alloc_realloc_classes()) return 20;
    return 0;
}

#ifdef GS_TARGET_WINDOWS
#include <win/win_base.h>

/* The fd-churn stress watches the table from a second thread. A lookup
 * that succeeds must see a consistent entry: std fds stay GS_WIN_FD_STD,
 * churn slots carry GS_WIN_FD_FILE with the dummy handle and flags 0.
 * Any mismatch (a torn write, a reused slot) is counted and fails the
 * test (review I2: the old thread threw the result away). */
static volatile int gs_win_fd_bad;
static volatile int gs_win_fd_go;

static DWORD WINAPI lookup_thread(LPVOID arg) {
    (void)arg;
    /* Start only when the churn loop does, so the two really overlap
     * (review M7: without a barrier the thread could finish first). */
    while (!gs_win_fd_go) {
        /* spin */
    }
    for (int i = 0; i < 20000; i++) {
        for (int fd = 0; fd < 64; fd++) {
            HANDLE hh; int kk, ff;
            if (gs_win_fd_get(fd, &hh, &kk, &ff) != 0) {
                continue;
            }
            if (kk != GS_WIN_FD_FILE && kk != GS_WIN_FD_STD) {
                gs_win_fd_bad = 1;
            } else if (hh == 0 || hh == INVALID_HANDLE_VALUE || ff != 0) {
                gs_win_fd_bad = 1;
            }
        }
    }
    return 0;
}

int main(void) {
    int rc = common_main();
    if (rc) {
        return rc;
    }

    gs_win_fd_init_std();
    HANDLE dummy = (HANDLE)0x1234;
    DWORD tid = 0;
    HANDLE th = CreateThread(0, 0, lookup_thread, 0, 0, &tid);
    if (!th) {
        /* A single-threaded run proves nothing (review M7). */
        return 21;
    }
    gs_win_fd_go = 1;
    for (int i = 0; i < 200; i++) {
        int fd = gs_win_fd_alloc(dummy, GS_WIN_FD_FILE, 0);
        if (fd < 0) return 22;
        if (gs_win_fd_close(fd) != 0) return 23;
    }
    WaitForSingleObject(th, 0xFFFFFFFFUL);
    CloseHandle(th);
    if (gs_win_fd_bad) return 24;
    (void)gs_win_fd_is_console(1);
    DWORD w = 0;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *m = "ok mem\nok windows: fd churn\n";
    WriteFile(h, m, (DWORD)strlen(m), &w, 0);
    return 0;
}

#else /* not GS_TARGET_WINDOWS */

int main(void) {
    void *r = mmap(0, 4096, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (r == MAP_FAILED) {
        return 1;
    }
    *(int *)r = 7;
    if (mprotect(r, 4096, PROT_READ)) {
        return 2;
    }
    if (munmap(r, 4096)) {
        return 3;
    }

    int rc = common_main();
    if (rc) {
        return rc;
    }

    write(1, "ok mem\n", 7);
    return 0;
}
#endif
