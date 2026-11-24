#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include <stddef.h>

#include "internal.h"
#include "lock.h"

/*
 * A simple first-fit heap for the freestanding library. Chunks come from
 * mmap in 1 MiB pieces; free blocks are kept in one list and split on use.
 * Blocks are not coalesced, which keeps the first version small. Large
 * requests get their own mapping and are unmapped on free.
 */

#define GS_ALIGN 16u
#define GS_CHUNK (1024u * 1024u)

struct gs_block {
    size_t size;             /* the whole block, header included */
    struct gs_block *next;   /* free list link */
    size_t large;            /* 1: its own mapping */
    size_t pad;              /* keep the payload 16-byte aligned */
};

static gs_lock gs_heap_lock;
static struct gs_block *gs_free;
static char *gs_bump;
static char *gs_end;

static size_t round_up(size_t size) {
    return (size + GS_ALIGN - 1u) & ~(size_t)(GS_ALIGN - 1u);
}

void *malloc(size_t size) {
    if (size > (size_t)-1 - (GS_ALIGN - 1u) - sizeof(struct gs_block)) {
        return 0;
    }
    size_t payload = round_up(size);
    if (payload == 0) {
        payload = GS_ALIGN;
    }
    size_t total = payload + sizeof(struct gs_block);

    gs_lock_acquire(&gs_heap_lock);

    struct gs_block **link = &gs_free;
    while (*link) {
        struct gs_block *block = *link;
        if (block->size >= total) {
            *link = block->next;
            if (block->size - total >= sizeof(struct gs_block) + GS_ALIGN) {
                struct gs_block *rest =
                    (struct gs_block *)((char *)block + total);
                rest->size = block->size - total;
                rest->large = 0;
                rest->next = gs_free;
                gs_free = rest;
                block->size = total;
            }
            gs_lock_release(&gs_heap_lock);
            block->large = 0;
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
        return block + 1;
    }

    if (!gs_bump || (size_t)(gs_end - gs_bump) < total) {
        void *mapping = gs_os_alloc(GS_CHUNK);
        if (!mapping) {
            gs_lock_release(&gs_heap_lock);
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
    gs_lock_release(&gs_heap_lock);
    return block + 1;
}

void free(void *ptr) {
    if (!ptr) {
        return;
    }
    struct gs_block *block = (struct gs_block *)ptr - 1;
    if (block->large) {
        gs_os_free(block, block->size);
        return;
    }
    gs_lock_acquire(&gs_heap_lock);
    block->next = gs_free;
    gs_free = block;
    gs_lock_release(&gs_heap_lock);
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
