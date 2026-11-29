#include <stddef.h>
#include <stdlib.h>

/*
 * Introsort: a median-of-three quicksort over byte-addressed elements with a
 * three-way partition, insertion sort for the short runs it leaves behind and
 * a heapsort fallback once the partition budget is spent.
 *
 * Properties the implementation keeps on purpose:
 *   - O(n log n) worst case: the partition depth is capped, and a capped run
 *     goes through heapsort instead of another quicksort level;
 *   - duplicate keys do not degrade: the partition yields the "< pivot",
 *     "== pivot" and "> pivot" runs, the pivot is never scanned again and the
 *     equal run is dropped whole (an all-equal input is finished in one
 *     level);
 *   - no element storage: the pivot is only referenced, never copied, so no
 *     VLA, no malloc and no per-element temporary is needed;
 *   - no alignment assumption: elements are moved with memcpy-typed 4/8-byte
 *     moves or a byte loop, never through a wider pointer type;
 *   - bounded stack: the smaller run is recursed into and the larger one is
 *     taken over by the loop, so at most log2(count) frames live at once.
 *
 * The element type is opaque; all addressing is `char *` plus byte strides.
 */

#define QSORT_CUTOFF 16

typedef int (*cmp_fn)(const void *, const void *);

/*
 * Copy `n` bytes between possibly unaligned, non-overlapping locations.
 * `__builtin_memcpy` with a constant size is what makes the 4- and 8-byte
 * cases below a single load/store pair: the library is built with
 * -fno-builtin, so a call to memcpy() would stay a call and cost more than
 * the move itself. Compilers without the builtin fall back to bytes.
 */
#if defined(__GNUC__)
#define QSORT_COPY(dst, src, n) __builtin_memcpy((dst), (src), (n))
#else
static void qsort_copy(char *dst, const char *src, size_t n) {
    for (size_t i = 0; i < n; i++) {
        dst[i] = src[i];
    }
}
#define QSORT_COPY(dst, src, n) qsort_copy((dst), (src), (n))
#endif

/* Inlined at every call site: a swap is a handful of moves, and a call would
   cost more than the move itself. Other compilers keep the call. */
#if defined(__GNUC__)
#define QSORT_INLINE static inline __attribute__((always_inline))
#else
#define QSORT_INLINE static
#endif

/*
 * Swap two elements of `size` bytes. The 4- and 8-byte cases cover int,
 * float, long and double keys; every other size goes through the byte loop,
 * which is correct for any size and any alignment.
 */
QSORT_INLINE void swap_elems(char *a, char *b, size_t size) {
    if (size == 4) {
        char t[4];
        QSORT_COPY(t, a, 4);
        QSORT_COPY(a, b, 4);
        QSORT_COPY(b, t, 4);
        return;
    }
    if (size == 8) {
        char t[8];
        QSORT_COPY(t, a, 8);
        QSORT_COPY(a, b, 8);
        QSORT_COPY(b, t, 8);
        return;
    }
    for (size_t i = 0; i < size; i++) {
        char t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}

/*
 * Insertion sort for runs of at most QSORT_CUTOFF elements. Stepping one
 * place at a time keeps it allocation-free for any element size and is cheap
 * on the nearly sorted runs the partition leaves behind.
 */
static void insertion_sort(char *base, size_t count, size_t size,
                           cmp_fn cmp) {
    for (size_t i = 1; i < count; i++) {
        char *item = base + i * size;
        while (item > base) {
            char *prev = item - size;
            if (cmp(prev, item) <= 0) {
                break;
            }
            swap_elems(prev, item, size);
            item = prev;
        }
    }
}

/*
 * Restore the max-heap property at `root` inside a heap of `count` elements.
 * The children of `root` are 2*root+1 and 2*root+2; the walk stops at the
 * first position that already dominates both children.
 */
static void sift_down(char *base, size_t root, size_t count, size_t size,
                      cmp_fn cmp) {
    for (;;) {
        size_t child = 2 * root + 1;
        if (child >= count) {
            return;
        }
        if (child + 1 < count &&
            cmp(base + child * size, base + (child + 1) * size) < 0) {
            child++;
        }
        if (cmp(base + root * size, base + child * size) >= 0) {
            return;
        }
        swap_elems(base + root * size, base + child * size, size);
        root = child;
    }
}

/*
 * Heapsort fallback for a run that exhausts the partition budget. It needs no
 * extra storage and never touches an element outside [0, count), so the worst
 * case stays O(n log n) whatever pivots the partitions picked.
 */
static void heap_sort(char *base, size_t count, size_t size, cmp_fn cmp) {
    if (count < 2) {
        return;
    }
    for (size_t i = count / 2; i-- > 0;) {
        sift_down(base, i, count, size, cmp);
    }
    for (size_t end = count; end-- > 1;) {
        swap_elems(base, base + end * size, size);
        sift_down(base, 0, end, size, cmp);
    }
}

/*
 * Sort base[0], base[count/2] and base[count-1] with three compare-exchanges
 * and move the median to index 0, where the partition uses it as the pivot
 * reference. The pivot slot is never written again until the scan is over, so
 * the comparisons need no temporary copy of the element.
 */
static void place_pivot(char *base, size_t count, size_t size, cmp_fn cmp) {
    /* Requires count >= 3: introsort_loop calls this only for runs above
       QSORT_CUTOFF, where mid and last are distinct from base. */
    char *mid = base + (count / 2) * size;
    char *last = base + (count - 1) * size;

    if (cmp(mid, base) < 0) {
        swap_elems(mid, base, size);
    }
    if (cmp(last, mid) < 0) {
        swap_elems(last, mid, size);
    }
    if (cmp(mid, base) < 0) {
        swap_elems(mid, base, size);
    }
    swap_elems(base, mid, size);
}

/*
 * Split [0, count) around the pivot into the runs below, equal to and above
 * it, and report the lengths of the first two; the caller derives the third.
 *
 * The scan is one branch per element: an element that compares below the
 * pivot is swapped into the growing "<" run, everything else is left in place
 * and only counted when it equals the pivot. An input without duplicate pivot
 * values, the common case for distinct keys, needs no second stage at all.
 * When the pivot does repeat, the ">= pivot" run is scanned once more to
 * gather the equal run directly behind the pivot, so equal keys are removed
 * from the recursion instead of being partitioned again.
 *
 * Invariants after the call: [0, n_less) < pivot, [n_less, n_less + n_equal)
 * == pivot, the rest > pivot. The two stages never read outside [0, count),
 * and the pivot reference at its final slot is not written by either.
 */
static void partition3(char *base, size_t count, size_t size, cmp_fn cmp,
                       size_t *n_less, size_t *n_equal) {
    place_pivot(base, count, size, cmp);

    char *end = base + count * size;
    char *lt = base + size;
    size_t n_left = 0;
    size_t n_repeated = 0;
    for (char *scan = lt; scan < end; scan += size) {
        int c = cmp(scan, base);
        if (c < 0) {
            swap_elems(lt, scan, size);
            lt += size;
            n_left++;
        } else {
            /* Kept branch-free: the element stays where it is, but this is
               the only signal that the pivot value occurs more than once. */
            n_repeated += (size_t)(c == 0);
        }
    }

    /* The pivot joins the end of the "<" run: the last element below the
       pivot moves to index 0, which is itself below the pivot. `lt` starts at
       base + size, so the swap is in range and self-swaps when the "<" run is
       empty. */
    swap_elems(base, lt - size, size);
    char *pivot = lt - size;

    /* The pivot itself plus every element counted in n_repeated makes the
       equal run; n_eq is built by the second pass and must stay equal to
       n_repeated + 1. */
    size_t n_eq = 1;
    if (n_repeated != 0) {
        /* Duplicate keys: collect the equal run right behind the pivot. The
           region is known to hold only elements >= pivot, so one comparison
           per element decides where it goes. */
        char *eq = pivot + size;
        for (char *scan = eq; scan < end; scan += size) {
            if (cmp(scan, pivot) == 0) {
                swap_elems(eq, scan, size);
                eq += size;
                n_eq++;
            }
        }
    }

    *n_less = n_left;
    *n_equal = n_eq;
}

/* 2 * floor(log2(count)): the partition depth introsort tolerates before it
   hands a run to heapsort. */
static unsigned int depth_limit(size_t count) {
    unsigned int log2 = 0;
    while (count > 1) {
        count >>= 1;
        log2++;
    }
    return 2 * log2;
}

static void introsort_loop(char *base, size_t count, size_t size, cmp_fn cmp,
                           unsigned int depth) {
    while (count > QSORT_CUTOFF) {
        if (depth == 0) {
            heap_sort(base, count, size, cmp);
            return;
        }
        depth--;

        size_t n_less = 0;
        size_t n_equal = 0;
        partition3(base, count, size, cmp, &n_less, &n_equal);
        size_t n_greater = count - n_less - n_equal;

        /* Recurse into the smaller run and loop on the larger one: the larger
           run needs no stack frame, so the depth stays logarithmic even when
           the pivot is consistently extreme. */
        if (n_less < n_greater) {
            introsort_loop(base, n_less, size, cmp, depth);
            base += (n_less + n_equal) * size;
            count = n_greater;
        } else {
            introsort_loop(base + (n_less + n_equal) * size, n_greater, size,
                           cmp, depth);
            count = n_less;
        }
    }
    insertion_sort(base, count, size, cmp);
}

void qsort(void *base, size_t count, size_t size,
           int (*compare)(const void *, const void *)) {
    /* Same guard order as before: nothing is dereferenced before all four
       conditions are known good. */
    if (!base || count < 2 || size == 0 || !compare) {
        return;
    }
    introsort_loop((char *)base, count, size, compare, depth_limit(count));
}
