#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#if defined(__linux__)
#include <sys/mman.h>
#endif

#include <stddef.h>

#include "internal.h"
#include "lock.h"

/*
 * A size-class heap for the freestanding library. Chunks still come from
 * mmap in 1 MiB pieces, but a small request is served from one of nine
 * power-of-two payload classes, each with its own free list, so malloc and
 * free of a small block are a list pop and a push instead of a first-fit
 * walk. Larger requests keep the first-fit list with splitting, and a
 * request over half a chunk gets its own mapping that is unmapped on free.
 *
 * The classes are payload sizes, not whole-block sizes: the 32-byte header
 * is charged on top, so a 1024-byte request takes a 1056-byte block rather
 * than the next power of two above 1056. A block's payload is its class
 * payload, which is a power of two; the class index is kept in the header
 * tag, so free needs one word and no arithmetic to find the list, and the
 * header stays the only per-block metadata.
 *
 * Blocks are never coalesced and a class block is never split: a freed
 * block only serves a request of its own class. The first-fit path splits
 * a block only when the tail is larger than the top class, so a small tail
 * is never stranded on a list no small request looks at; a chunk tail too
 * short for the next request is abandoned (at most one class size per
 * chunk). Rounding a request up to the next power of two can spend up to
 * about twice the bytes asked for (2049 bytes take 4128), which is the
 * price of a class lookup that needs no table.
 *
 * The global lists are always behind gs_heap_lock, whose acquire and release
 * cost about 10 ns on this machine: a pair that locked twice would spend
 * most of a 14 ns budget on the lock whatever the lists did. Each thread
 * therefore also keeps a cache of the nine classes (16..4096 bytes,
 * GS_CACHE_DEPTH blocks per class) in its own TLS block. A cache hit is a
 * thread-local pop or push with no lock; a miss refills a batch of one
 * class under one lock, and a full cache flushes its class back under one
 * lock, so the lock is taken once per GS_CACHE_DEPTH operations rather
 * than once per operation. Blocks above the class range keep the locked
 * paths.
 *
 * The cache is per-thread state, so a worker has to hand back whatever it
 * still holds before its TLS block is unmapped: pthread_exit calls
 * __gs_malloc_thread_cleanup, which flushes every class and then disables
 * the cache so a later call in a destructor-like path goes straight to the
 * locked lists instead of filling a block nobody will ever see. A block
 * freed by a thread that did not allocate it lands in the freeing thread's
 * cache; that is allowed, because the class tag in the block header names
 * the class and the cache never mixes classes. The allocator stays
 * unhardened against a double free, as before.
 */

#define GS_ALIGN 16u
#define GS_CHUNK (1024u * 1024u)

/* Binned payloads are GS_PAYLOAD_MIN << index for index 0..GS_SMALL_BINS-1,
 * that is 16, 32, 64, ..., 4096 bytes. */
#define GS_PAYLOAD_MIN 16u
#define GS_PAYLOAD_MAX 4096u
#define GS_SMALL_BINS 9u

struct gs_block {
    size_t size;             /* the whole block, header included */
    struct gs_block *next;   /* free list link */
    size_t large;            /* 1: its own mapping */
    /* Keeps the payload 16-byte aligned, and doubles as the class tag: the
     * class index plus one for a class block, zero for a first-fit block or
     * a dedicated mapping. free reads this one word instead of the size,
     * the mapping flag and a log2 to find the class. */
    size_t tag;
};

/* The class bound and the alignment of every later block depend on the
 * header being a multiple of 16, and the class payloads being powers of
 * two depend on nothing else moving. */
_Static_assert(sizeof(struct gs_block) == 32,
               "the allocator assumes a 32-byte block header");

/* A class block is at most the top class payload plus the header; the
 * first-fit list holds only blocks larger than that. */
#define GS_SMALL_MAX (GS_PAYLOAD_MAX + sizeof(struct gs_block))

/* The per-thread cache covers every class, so a small malloc and free need
 * no class bound check: the class index is the exponent of the payload,
 * 0..GS_SMALL_BINS-1, and the tag in the header is that index plus one.
 * Eight blocks per class make a miss a batch move of a whole cache line of
 * pointers and put the lock on one operation in eight once the global list
 * has blocks; a cold bin carves one block per allocation until the cache
 * has drained a batch. */
#define GS_CACHE_CLASSES GS_SMALL_BINS
#define GS_CACHE_DEPTH 8u

static gs_lock gs_heap_lock;
static struct gs_block *gs_bins[GS_SMALL_BINS];
static struct gs_block *gs_free;   /* blocks larger than GS_SMALL_MAX */
static char *gs_bump;
static char *gs_end;

#if defined(__linux__)
/*
 * The cache of one thread. The counts and the disabled flag share the
 * first cache line, the struct itself is aligned to 64 bytes and the slot
 * array starts at offset 64, so each class occupies exactly one cache line
 * and a pop or a push touches two lines at most. `disabled` is set once by
 * the exit hook and is only ever read by this thread, so no atomic is
 * needed.
 *
 * A worker starts with a zeroed .tbss copy of this struct, so an empty
 * cache and disabled == 0 are the initial state; the main thread gets the
 * same through __gs_tls_init. A target without TLS must not build this
 * file at all: aarch64-none keeps core/malloc.c out of its source list,
 * so this cache never reaches an image that has no thread pointer.
 */
struct gs_cache {
    unsigned count[GS_CACHE_CLASSES];   /* 36 bytes for nine classes */
    unsigned disabled;                  /* the rest of the 64-byte header */
    unsigned char pad[64 - GS_CACHE_CLASSES * 4 - 4];
    struct gs_block *block[GS_CACHE_CLASSES][GS_CACHE_DEPTH];
};

_Static_assert(sizeof(struct gs_cache)
                   == 64u + GS_CACHE_CLASSES * GS_CACHE_DEPTH * 8u,
               "the slot array must start on a 64-byte boundary");

static __thread struct gs_cache gs_tcache __attribute__((aligned(64)));
_Static_assert(__alignof__(gs_tcache) == 64,
               "the cache must start on a 64-byte boundary");
#endif

static size_t round_up(size_t size) {
    return (size + GS_ALIGN - 1u) & ~(size_t)(GS_ALIGN - 1u);
}

/*
 * floor(log2(value)) for value >= 1. One count of leading zeros is the
 * machine's own instruction (bsr on x86-64, clz on aarch64), so this links
 * no libgcc helper; the shift loop is the fallback for a compiler without
 * the builtin. malloc uses it once: floor(log2(payload - 1)) + 1 is the
 * exponent of the next power of two, and the class index after the minimum
 * exponent is subtracted. free does not need it, because the block header
 * carries the class tag.
 */
static unsigned floor_log2(size_t value) {
#if defined(__GNUC__) || defined(__clang__)
    /* clzll, not clzl: `unsigned long` is 32-bit on LLP64 Windows, so a
     * clzl over a size_t (64-bit there) counts only the low half and
     * returns an exponent far past the class table. unsigned long long
     * is size_t-wide on both LP64 and LLP64. */
    return (unsigned)(sizeof(unsigned long long) * 8u) - 1u
           - (unsigned)__builtin_clzll((unsigned long long)value);
#else
    unsigned exponent = 0;
    while ((value >>= 1) != 0) {
        exponent++;
    }
    return exponent;
#endif
}

/*
 * Carve a block of exactly `total` bytes from the bump chunk, mapping a new
 * chunk when the current one is too short. Called with the heap lock held.
 * Returns NULL when the mapping fails. The short tail of a chunk is
 * abandoned rather than made into a smaller block. `tag` is zero for a
 * first-fit block and the class index plus one for a class block.
 */
static struct gs_block *carve(size_t total, size_t tag) {
    if (!gs_bump || (size_t)(gs_end - gs_bump) < total) {
        void *mapping = gs_os_alloc(GS_CHUNK);
        if (!mapping) {
            return 0;
        }
        gs_bump = (char *)mapping;
        gs_end = gs_bump + GS_CHUNK;
    }
    struct gs_block *block = (struct gs_block *)gs_bump;
    gs_bump += total;
    block->size = total;
    block->next = 0;
    block->large = 0;
    block->tag = tag;
    return block;
}

#if defined(__linux__)
/*
 * Refill the cache of one class and return the first block of the batch.
 * Called without the lock by the slow half of a small malloc. The whole
 * cache is filled in one critical section; the block at the last slot is
 * returned and the rest stay cached. An empty bin carves a fresh class
 * block, exactly as the locked path would, and returns NULL only when the
 * mapping fails.
 */
static void *cache_malloc(unsigned index, size_t class_size) {
    unsigned n = 0;
    struct gs_block *block;

    gs_lock_acquire(&gs_heap_lock);
    while (n < GS_CACHE_DEPTH && (block = gs_bins[index]) != 0) {
        gs_bins[index] = block->next;
        gs_tcache.block[index][n] = block;
        n++;
    }
    if (n == 0) {
        block = carve(class_size + sizeof(struct gs_block), index + 1u);
        gs_lock_release(&gs_heap_lock);
        return block ? block + 1 : 0;
    }
    block = gs_tcache.block[index][n - 1u];
    gs_tcache.count[index] = n - 1u;
    gs_lock_release(&gs_heap_lock);
    return block + 1;
}

/*
 * Return every cached block of one class to the global list of that class.
 * Called without the lock; an empty class costs a load and a compare. The
 * slot index is the class that free computed from the block tag, so a block
 * from another thread's allocation still goes back to its own class. The
 * count drops to zero inside the critical section, so the flush and the
 * next push cannot interleave: only this thread reads its own cache.
 */
static void cache_flush(unsigned index) {
    unsigned n = gs_tcache.count[index];
    unsigned i;

    if (n == 0) {
        return;
    }
    gs_lock_acquire(&gs_heap_lock);
    for (i = 0; i < n; i++) {
        struct gs_block *block = gs_tcache.block[index][i];
        block->next = gs_bins[index];
        gs_bins[index] = block;
    }
    gs_tcache.count[index] = 0;
    gs_lock_release(&gs_heap_lock);
}
#endif

void *malloc(size_t size) {
    if (size > (size_t)-1 - (GS_ALIGN - 1u) - sizeof(struct gs_block)) {
        return 0;
    }
    size_t payload = round_up(size);
    if (payload < GS_PAYLOAD_MIN) {
        payload = GS_PAYLOAD_MIN;
    }

    if (payload <= GS_PAYLOAD_MAX) {
        /* The exponent of the next power of two at or above the payload
         * is the class index once the minimum exponent is subtracted. The
         * index is always a valid class index here, so the cache needs no
         * bound check; only the disabled flag can send this to the locked
         * path. */
        unsigned exponent = floor_log2(payload - 1u) + 1u;
        unsigned index = exponent - 4u;
#if defined(__linux__)
        if (!gs_tcache.disabled) {
            unsigned cached = gs_tcache.count[index];
            if (cached) {
                gs_tcache.count[index] = cached - 1u;
                return gs_tcache.block[index][cached - 1u] + 1;
            }
            return cache_malloc(index, (size_t)1u << exponent);
        }
#endif
        gs_lock_acquire(&gs_heap_lock);
        struct gs_block *block = gs_bins[index];
        if (block) {
            gs_bins[index] = block->next;
            gs_lock_release(&gs_heap_lock);
            return block + 1;
        }
        block = carve(((size_t)1u << exponent) + sizeof(struct gs_block),
                      index + 1u);
        gs_lock_release(&gs_heap_lock);
        return block ? block + 1 : 0;
    }

    gs_lock_acquire(&gs_heap_lock);

    size_t total = payload + sizeof(struct gs_block);
    struct gs_block **link = &gs_free;
    while (*link) {
        struct gs_block *block = *link;
        if (block->size >= total) {
            *link = block->next;
            /* Split only when the tail is still a first-fit block: a tail
             * at or below the top class would be stranded, because no
             * small request searches this list. */
            size_t rest = block->size - total;
            if (rest > GS_SMALL_MAX) {
                struct gs_block *tail =
                    (struct gs_block *)((char *)block + total);
                tail->size = rest;
                tail->large = 0;
                tail->tag = 0;
                tail->next = gs_free;
                gs_free = tail;
                block->size = total;
            }
            gs_lock_release(&gs_heap_lock);
            return block + 1;
        }
        link = &block->next;
    }

    if (total > GS_CHUNK / 2u) {
        gs_lock_release(&gs_heap_lock);
        void *mapping = gs_os_alloc(total);
        if (!mapping) {
            return 0;
        }
        struct gs_block *block = (struct gs_block *)mapping;
        block->size = total;
        block->next = 0;
        block->large = 1;
        block->tag = 0;
        return block + 1;
    }

    struct gs_block *block = carve(total, 0);
    gs_lock_release(&gs_heap_lock);
    return block ? block + 1 : 0;
}

void free(void *ptr) {
    if (!ptr) {
        return;
    }
    struct gs_block *block = (struct gs_block *)ptr - 1;
    /*
     * One header word decides everything: a nonzero tag is the class index
     * plus one of a class block, and zero means a first-fit block or a
     * dedicated mapping, which the large flag then tells apart. The header
     * sits in one cache line, so this is a single load instead of a size
     * load, a mapping-flag load and a log2.
     */
    size_t tag = block->tag;
    if (tag) {
        unsigned index = (unsigned)(tag - 1u);
#if defined(__linux__)
        if (!gs_tcache.disabled) {
            unsigned cached = gs_tcache.count[index];
            /* A full class flushes itself first, so the push below never
             * overruns the eight slots and the lock is taken once per
             * GS_CACHE_DEPTH frees of that class. */
            if (cached == GS_CACHE_DEPTH) {
                cache_flush(index);
                cached = 0;
            }
            gs_tcache.block[index][cached] = block;
            gs_tcache.count[index] = cached + 1u;
            return;
        }
#endif
        gs_lock_acquire(&gs_heap_lock);
        block->next = gs_bins[index];
        gs_bins[index] = block;
        gs_lock_release(&gs_heap_lock);
        return;
    }
    if (block->large) {
        /* An aligned_alloc block carries the mapping base in next: its
         * header sits 32 bytes before the aligned pointer, wherever the
         * alignment put it, and the mapping starts lower. A plain large
         * block has next == 0 and its header at the mapping base. */
        gs_os_free(block->next ? (void *)block->next : (void *)block,
                   block->size);
        return;
    }
    gs_lock_acquire(&gs_heap_lock);
    block->next = gs_free;
    gs_free = block;
    gs_lock_release(&gs_heap_lock);
}

/* POSIX aligned_alloc: the returned pointer is `alignment`-aligned and
 * free() accepts it. A dedicated mapping carries the worst-case alignment
 * padding; the 32-byte block header is written 32 bytes before the
 * returned pointer, wherever the alignment put it, and records the mapping
 * base in next for free's large branch. Alignment must be a power of two;
 * anything below the allocator's own 16 is raised to it. */
void *aligned_alloc(size_t alignment, size_t size) {
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
        errno = EINVAL;
        return 0;
    }
    if (alignment < GS_ALIGN) {
        alignment = GS_ALIGN;
    }
    if (size > (size_t)-1 - alignment - sizeof(struct gs_block)) {
        errno = ENOMEM;
        return 0;
    }
    size_t total = sizeof(struct gs_block) + alignment + size;
    gs_lock_acquire(&gs_heap_lock);
    void *mapping = gs_os_alloc(total);
    if (!mapping) {
        gs_lock_release(&gs_heap_lock);
        errno = ENOMEM;
        return 0;
    }
    uintptr_t payload = (uintptr_t)mapping + sizeof(struct gs_block);
    uintptr_t aligned = (payload + alignment - 1) & ~(uintptr_t)(alignment - 1);
    struct gs_block *block =
        (struct gs_block *)(aligned - sizeof(struct gs_block));
    block->size = total;
    block->next = (struct gs_block *)mapping;
    block->large = 1;
    block->tag = 0;
    gs_lock_release(&gs_heap_lock);
    return (void *)aligned;
}

/*
 * Hand the calling thread's cached blocks back to the global lists and stop
 * the cache from taking more. pthread_exit calls it after the key
 * destructors (which may allocate) and before the TCB and TLS block are
 * unmapped, because the cache itself lives in that block: a block left in
 * it would be mapped away with the TLS block and never reused. The flush
 * goes through the same class index free used, so a block freed by a
 * thread that did not allocate it still returns to its own class.
 *
 * The main thread does not need this at process exit: the whole address
 * space goes away with the process. A target without TLS does not build
 * this file, so the hook has nothing to do there.
 */
void __gs_malloc_thread_cleanup(void) {
#if defined(__linux__)
    unsigned i;

    for (i = 0; i < GS_CACHE_CLASSES; i++) {
        cache_flush(i);
    }
    gs_tcache.disabled = 1;
#endif
}

void *calloc(size_t count, size_t size) {
    if (count && size > (size_t)-1 / count) {
        return 0;
    }
    size_t total = count * size;
    void *ptr = malloc(total);
    if (ptr) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void *realloc(void *ptr, size_t size) {
    if (!ptr) {
        return malloc(size);
    }
    if (size == 0) {
        free(ptr);
        return 0;
    }
    struct gs_block *block = (struct gs_block *)ptr - 1;
    /* A class block keeps its class payload, so this is what the block can
     * already hold: a request that fits does not move it. */
    size_t old = block->size - sizeof(struct gs_block);
    if (old >= size) {
        return ptr;
    }
    void *next = malloc(size);
    if (!next) {
        return 0;
    }
    memcpy(next, ptr, old);
    free(ptr);
    return next;
}
