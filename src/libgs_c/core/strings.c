#include <string.h>
#include <stdlib.h>
#include <errno.h>

#include <stddef.h>
#include <stdint.h>

/*
 * x86-64 is the only target with a vector path: SSE2 is part of the
 * x86-64 baseline, so the fast paths below need no run-time dispatch and
 * no extra target flags. Every other target (aarch64-linux, the bare
 * aarch64-none, and any later port) compiles the portable byte loop
 * alone, so the file stays correct without a NEON or RVV equivalent.
 *
 * The loops are hand written because the optimizer turned the old byte
 * loops into one unaligned 16-byte move per iteration, which leaves the
 * loop latency bound; the paths here keep several blocks in flight for
 * the bulk and handle the sub-16-byte remainder byte by byte.
 */
#if defined(__x86_64__)
#include <emmintrin.h>
#define GS_MEM_SSE2 1
#endif

/*
 * Two compiler options matter for these functions and neither can be left
 * to chance:
 *
 * - align-loops=32: on the Sandy Bridge class of x86-64 the loop stream
 *   detector stops chaining a loop whose head straddles a fetch window,
 *   and the iteration then pays a fetch bubble. The bulk loop of memcpy
 *   is 8% slower with an unaligned head. Asking for the alignment on
 *   every function with a vector loop also keeps the numbers independent
 *   of where the linker happens to place the section.
 *
 * - no-tree-loop-distribute-patterns: without it GCC 15 rewrites the
 *   byte tail of memset into a call to memset itself, which recurses
 *   forever. calloc and malloc run through these functions, so a
 *   self-call is not a slow path but a dead stack. The same rewrite
 *   could turn memmove's backward loop into a call to memmove. The
 *   t_mem sweeps cover every length below 128, in particular the
 *   lengths that reach a tail loop, so a compiler that drops this
 *   protection fails the acceptance suite instead of corrupting memory
 *   at run time.
 *
 * Other compilers and targets see an empty macro.
 */
#if defined(__GNUC__) && !defined(__clang__)
#if defined(GS_MEM_SSE2)
#define GS_MEM_LOOPS                                                   \
    __attribute__((                                                    \
        optimize("align-loops=32", "no-tree-loop-distribute-patterns")))
#else
#define GS_MEM_LOOPS __attribute__((optimize("no-tree-loop-distribute-patterns")))
#endif
#else
#define GS_MEM_LOOPS
#endif

/*
 * A copy moves whole 16-byte blocks only while a full block fits in n and
 * finishes with a byte loop, so it never touches a byte outside [0, n): a
 * caller whose range ends exactly at the end of a mapping does not fault,
 * and n == 0 returns without dereferencing either pointer.
 *
 * The size classes keep the branch chain off the bulk path: the small
 * classes return early, so a large copy reaches the wide loop through one
 * not-taken test and a 16-byte copy reaches its single block through
 * three. Unaligned vector moves have no penalty on x86-64 parts from the
 * last two decades, so no prologue aligns the pointers.
 */
GS_MEM_LOOPS void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i = 0;
#if defined(GS_MEM_SSE2)
    if (n < 128) {
        if (n < 16) {
            for (; i < n; i++) {
                d[i] = s[i];
            }
            return dst;
        }
        if (n < 64) {
            /* One block per iteration; n >= 16 makes it run at least
             * once. */
            do {
                _mm_storeu_si128((__m128i *)(d + i),
                                 _mm_loadu_si128((const __m128i *)(s + i)));
                i += 16;
            } while (i + 16 <= n);
        } else {
            /* 64..127 bytes: one whole cache line as straight-line
             * code, then the remaining blocks. */
            __m128i b0 = _mm_loadu_si128((const __m128i *)(s));
            __m128i b1 = _mm_loadu_si128((const __m128i *)(s + 16));
            __m128i b2 = _mm_loadu_si128((const __m128i *)(s + 32));
            __m128i b3 = _mm_loadu_si128((const __m128i *)(s + 48));
            _mm_storeu_si128((__m128i *)(d), b0);
            _mm_storeu_si128((__m128i *)(d + 16), b1);
            _mm_storeu_si128((__m128i *)(d + 32), b2);
            _mm_storeu_si128((__m128i *)(d + 48), b3);
            i = 64;
            while (i + 16 <= n) {
                _mm_storeu_si128((__m128i *)(d + i),
                                 _mm_loadu_si128((const __m128i *)(s + i)));
                i += 16;
            }
        }
        for (; i < n; i++) {
            d[i] = s[i];
        }
        return dst;
    }
    /* Bulk: eight blocks per iteration. The loop bookkeeping (two
     * adds, a compare and a branch) is then amortized over 128 bytes,
     * which on a 4 KiB copy is what lets the store port stay busy. */
    for (; i + 128 <= n; i += 128) {
        __m128i a0 = _mm_loadu_si128((const __m128i *)(s + i));
        __m128i a1 = _mm_loadu_si128((const __m128i *)(s + i + 16));
        __m128i a2 = _mm_loadu_si128((const __m128i *)(s + i + 32));
        __m128i a3 = _mm_loadu_si128((const __m128i *)(s + i + 48));
        __m128i a4 = _mm_loadu_si128((const __m128i *)(s + i + 64));
        __m128i a5 = _mm_loadu_si128((const __m128i *)(s + i + 80));
        __m128i a6 = _mm_loadu_si128((const __m128i *)(s + i + 96));
        __m128i a7 = _mm_loadu_si128((const __m128i *)(s + i + 112));
        _mm_storeu_si128((__m128i *)(d + i), a0);
        _mm_storeu_si128((__m128i *)(d + i + 16), a1);
        _mm_storeu_si128((__m128i *)(d + i + 32), a2);
        _mm_storeu_si128((__m128i *)(d + i + 48), a3);
        _mm_storeu_si128((__m128i *)(d + i + 64), a4);
        _mm_storeu_si128((__m128i *)(d + i + 80), a5);
        _mm_storeu_si128((__m128i *)(d + i + 96), a6);
        _mm_storeu_si128((__m128i *)(d + i + 112), a7);
    }
    /* One 64-byte step: a 128..191-byte copy fills a whole cache line
     * here instead of dropping to the 16-byte loop. */
    if (i + 64 <= n) {
        __m128i b0 = _mm_loadu_si128((const __m128i *)(s + i));
        __m128i b1 = _mm_loadu_si128((const __m128i *)(s + i + 16));
        __m128i b2 = _mm_loadu_si128((const __m128i *)(s + i + 32));
        __m128i b3 = _mm_loadu_si128((const __m128i *)(s + i + 48));
        _mm_storeu_si128((__m128i *)(d + i), b0);
        _mm_storeu_si128((__m128i *)(d + i + 16), b1);
        _mm_storeu_si128((__m128i *)(d + i + 32), b2);
        _mm_storeu_si128((__m128i *)(d + i + 48), b3);
        i += 64;
    }
    for (; i + 16 <= n; i += 16) {
        _mm_storeu_si128((__m128i *)(d + i),
                         _mm_loadu_si128((const __m128i *)(s + i)));
    }
#endif
    for (; i < n; i++) {
        d[i] = s[i];
    }
    return dst;
}

/*
 * memmove keeps the direction rule in address arithmetic, not in pointer
 * relational operators, so a caller that compares unrelated objects (the
 * only way to test overlap in C) stays clear of undefined behavior.
 *
 * dst > src and overlapping: the copy runs backwards from the last byte.
 * Copying a block reads all 16 bytes before storing them, and every
 * store lands above the source range of the blocks still to come, so
 * each source byte is read before the overlapping store can replace it.
 */
GS_MEM_LOOPS void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    uintptr_t di = (uintptr_t)d;
    uintptr_t si = (uintptr_t)s;
    if (di <= si || di - si >= n) {
        /* No overlap (or the same address): the forward copy is the
         * faster direction, and memcpy never reads past n either. */
        return memcpy(dst, src, n);
    }
    size_t i = n;
#if defined(GS_MEM_SSE2)
    for (; i >= 16; i -= 16) {
        _mm_storeu_si128((__m128i *)(d + i - 16),
                         _mm_loadu_si128((const __m128i *)(s + i - 16)));
    }
#endif
    /* i is now the count of leading bytes still to move, and going down
     * is what makes the overlap safe. */
    while (i > 0) {
        i--;
        d[i] = s[i];
    }
    return dst;
}

/*
 * Same size classes and the same no-byte-outside-[0, n) rule as memcpy;
 * the fill value is broadcast once, before the first store.
 */
GS_MEM_LOOPS void *memset(void *dst, int value, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    unsigned char v = (unsigned char)value;
    size_t i = 0;
#if defined(GS_MEM_SSE2)
    if (n >= 64) {
        __m128i x = _mm_set1_epi8((char)v);
        if (n >= 128) {
            for (; i + 128 <= n; i += 128) {
                _mm_storeu_si128((__m128i *)(d + i), x);
                _mm_storeu_si128((__m128i *)(d + i + 16), x);
                _mm_storeu_si128((__m128i *)(d + i + 32), x);
                _mm_storeu_si128((__m128i *)(d + i + 48), x);
                _mm_storeu_si128((__m128i *)(d + i + 64), x);
                _mm_storeu_si128((__m128i *)(d + i + 80), x);
                _mm_storeu_si128((__m128i *)(d + i + 96), x);
                _mm_storeu_si128((__m128i *)(d + i + 112), x);
            }
            if (i + 64 <= n) {
                _mm_storeu_si128((__m128i *)(d + i), x);
                _mm_storeu_si128((__m128i *)(d + i + 16), x);
                _mm_storeu_si128((__m128i *)(d + i + 32), x);
                _mm_storeu_si128((__m128i *)(d + i + 48), x);
                i += 64;
            }
        } else {
            /* 64..127 bytes: one whole cache line as straight-line
             * code, then the remaining blocks. */
            _mm_storeu_si128((__m128i *)(d), x);
            _mm_storeu_si128((__m128i *)(d + 16), x);
            _mm_storeu_si128((__m128i *)(d + 32), x);
            _mm_storeu_si128((__m128i *)(d + 48), x);
            i = 64;
        }
        while (i + 16 <= n) {
            _mm_storeu_si128((__m128i *)(d + i), x);
            i += 16;
        }
    } else if (n >= 16) {
        __m128i x = _mm_set1_epi8((char)v);
        do {
            _mm_storeu_si128((__m128i *)(d + i), x);
            i += 16;
        } while (i + 16 <= n);
    }
#endif
    for (; i < n; i++) {
        d[i] = v;
    }
    return dst;
}

/*
 * The result is the sign of the first differing byte compared as
 * unsigned char, never the native word order. No byte swap is needed to
 * stay correct on either endianness: the mismatch path locates the first
 * differing byte (the byte scan of a 64-byte group, the vector mask of a
 * 16-byte block, or the xor of an 8-byte word) and compares that one
 * byte, which reads memory in address order.
 */
GS_MEM_LOOPS int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    size_t i = 0;
#if defined(GS_MEM_SSE2)
    /* Four blocks per test: the four masks are ANDed, so the loop
     * branches once per 64 bytes instead of once per 16 and the branch
     * no longer waits on a single compare result. Reads stay inside
     * [0, n) because the loop runs only while 64 bytes remain. */
    for (; i + 64 <= n; i += 64) {
        __m128i m0 = _mm_cmpeq_epi8(
            _mm_loadu_si128((const __m128i *)(x + i)),
            _mm_loadu_si128((const __m128i *)(y + i)));
        __m128i m1 = _mm_cmpeq_epi8(
            _mm_loadu_si128((const __m128i *)(x + i + 16)),
            _mm_loadu_si128((const __m128i *)(y + i + 16)));
        __m128i m2 = _mm_cmpeq_epi8(
            _mm_loadu_si128((const __m128i *)(x + i + 32)),
            _mm_loadu_si128((const __m128i *)(y + i + 32)));
        __m128i m3 = _mm_cmpeq_epi8(
            _mm_loadu_si128((const __m128i *)(x + i + 48)),
            _mm_loadu_si128((const __m128i *)(y + i + 48)));
        __m128i all = _mm_and_si128(_mm_and_si128(m0, m1),
                                    _mm_and_si128(m2, m3));
        if (_mm_movemask_epi8(all) != 0xFFFF) {
            /* A difference inside these 64 bytes: locate the first one
             * byte by byte. Only this path pays for the scan. */
            size_t k = 0;
            while (x[i + k] == y[i + k]) {
                k++;
            }
            return x[i + k] < y[i + k] ? -1 : 1;
        }
    }
    for (; i + 16 <= n; i += 16) {
        __m128i va = _mm_loadu_si128((const __m128i *)(x + i));
        __m128i vb = _mm_loadu_si128((const __m128i *)(y + i));
        unsigned mask = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(va, vb));
        if (mask != 0xFFFFu) {
            /* movemask numbers its bits in memory order: bit 0 is the
             * byte at offset i, so the first clear bit is the first
             * differing byte. */
            unsigned k = (unsigned)__builtin_ctz(~mask & 0xFFFFu);
            return x[i + k] < y[i + k] ? -1 : 1;
        }
    }
    /* A word is read only when all 8 of its bytes are inside [0, n). */
    for (; i + 8 <= n; i += 8) {
        unsigned long long wa = (unsigned long long)_mm_cvtsi128_si64(
            _mm_loadl_epi64((const __m128i *)(x + i)));
        unsigned long long wb = (unsigned long long)_mm_cvtsi128_si64(
            _mm_loadl_epi64((const __m128i *)(y + i)));
        if (wa != wb) {
            unsigned k = (unsigned)(__builtin_ctzll(wa ^ wb) >> 3);
            return x[i + k] < y[i + k] ? -1 : 1;
        }
    }
#endif
    for (; i < n; i++) {
        if (x[i] != y[i]) {
            return x[i] < y[i] ? -1 : 1;
        }
    }
    return 0;
}

/*
 * A 16-byte load may read past the match, but only if it cannot leave the
 * page that holds the match: the byte loop below moves the pointer up to
 * the next 16-byte boundary first, and an aligned 16-byte load never
 * crosses a page (pages are at least 16 bytes and 16-byte aligned). The
 * loop stops at the match or at the end of the searched range, so the
 * aligned loads that follow always start on a mapped byte.
 */
GS_MEM_LOOPS void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char *)s;
    unsigned char uc = (unsigned char)c;
    size_t i = 0;
#if defined(GS_MEM_SSE2)
    __m128i vc = _mm_set1_epi8((char)uc);
    while (i < n && ((uintptr_t)(p + i) & 15u) != 0) {
        if (p[i] == uc) {
            return (void *)(p + i);
        }
        i++;
    }
    for (; i + 16 <= n; i += 16) {
        __m128i v = _mm_load_si128((const __m128i *)(p + i));
        unsigned mask = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(v, vc));
        if (mask != 0) {
            return (void *)(p + i + __builtin_ctz(mask));
        }
    }
#endif
    for (; i < n; i++) {
        if (p[i] == uc) {
            return (void *)(p + i);
        }
    }
    return 0;
}

/*
 * Same alignment rule as memchr, but the scan has no length bound: it
 * stops at the first zero byte, and the byte loop proves every byte it
 * skips is non-zero, so the first aligned load starts on a byte the
 * string owns. A string that ends in the last byte of a mapping never
 * sees a vector load past it.
 */
GS_MEM_LOOPS size_t strlen(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
#if defined(GS_MEM_SSE2)
    __m128i zero = _mm_setzero_si128();
    while (((uintptr_t)(p + i) & 15u) != 0) {
        if (p[i] == 0) {
            return i;
        }
        i++;
    }
    for (;; i += 16) {
        __m128i v = _mm_load_si128((const __m128i *)(p + i));
        unsigned mask = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(v, zero));
        if (mask != 0) {
            return i + (size_t)__builtin_ctz(mask);
        }
    }
#else
    while (p[i]) {
        i++;
    }
    return i;
#endif
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    if (*a == *b) {
        return 0;
    }
    return *a < *b ? -1 : 1;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
        if (a[i] == 0) {
            return 0;
        }
    }
    return 0;
}

char *strcpy(char *dst, const char *src) {
    /* The length is known after strlen, so the move itself is the fast
     * copy; the NUL travels with it. */
    memcpy(dst, src, strlen(src) + 1);
    return dst;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    while (i < n && src[i]) {
        dst[i] = src[i];
        i++;
    }
    while (i < n) {
        dst[i] = 0;
        i++;
    }
    return dst;
}

char *strcat(char *dst, const char *src) {
    memcpy(dst + strlen(dst), src, strlen(src) + 1);
    return dst;
}

char *strchr(const char *s, int c) {
    for (;; s++) {
        if (*s == (char)c) {
            return (char *)s;
        }
        if (*s == 0) {
            return 0;
        }
    }
}

char *strrchr(const char *s, int c) {
    const char *last = 0;
    for (;; s++) {
        if (*s == (char)c) {
            last = s;
        }
        if (*s == 0) {
            return (char *)last;
        }
    }
}

char *strstr(const char *haystack, const char *needle) {
    if (!*needle) {
        return (char *)haystack;
    }
    for (; *haystack; haystack++) {
        const char *h = haystack;
        const char *n = needle;
        while (*h && *n && *h == *n) {
            h++;
            n++;
        }
        if (!*n) {
            return (char *)haystack;
        }
    }
    return 0;
}

char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    if (copy) {
        memcpy(copy, s, n);
    }
    return copy;
}

char *strerror(int err) {
    switch (err) {
    case 0: return (char *)"Success";
    case ENOENT: return (char *)"No such file or directory";
    case EINTR: return (char *)"Interrupted system call";
    case EBADF: return (char *)"Bad file descriptor";
    case EEXIST: return (char *)"File exists";
    case ENOSYS: return (char *)"Function not implemented";
    case ETIMEDOUT: return (char *)"Connection timed out";
    default: return (char *)"Unknown error";
    }
}
