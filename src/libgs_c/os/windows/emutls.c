/* The emutls runtime of the x86_64-windows target. mingw gcc compiles
 * every `__thread` variable into calls to __emutls_get_address over a
 * control object (__emutls_v.<var>), and -nostdlib leaves no libgcc to
 * provide it (spike Task 1, section 4: emutls is this toolchain's
 * default, native PE-TLS is unreachable by flags). This is our
 * provider, per design S8 4.1a: one TlsAlloc slot holds a per-thread
 * table of instance pointers; an instance is HeapAlloc'd zeroed memory
 * of the control's size, seeded from the control's template when it
 * has one. Instances and the per-thread table are never freed - the
 * per-thread leak design 4.1a documents (threads live long).
 *
 * The control object layout is measured on gcc 13.2 mingw (Task 2
 * probe), not assumed: size@0, align@8, index@16, template@24, 32
 * bytes total, with size and align 8 bytes wide on this LLP64 target.
 */
#include <win/win_base.h>

struct gs_emutls_control {
    unsigned long long size;
    unsigned long long align;
    size_t index;          /* 0 = not issued yet, else 1-based */
    const void *templ;
};

/* Per-thread table: instances indexed by the emutls index. Owned by
 * one thread (its TlsGetValue), so growing it needs no lock. */
struct gs_emutls_table {
    size_t cap;
    void *items[];
};

static volatile LONG gs_slot = -1;      /* TLS_OUT_OF_INDEXES */
static volatile size_t gs_next_index;   /* last issued emutls index */

static DWORD gs_emutls_slot(void)
{
    LONG s = gs_slot;
    if (s < 0) {
        /* TlsAlloc speaks LPVOID (pseudo-handles); real indices are
         * small, failure is all-ones. */
        size_t fresh = (size_t)TlsAlloc();
        if (fresh == (size_t)-1) return TLS_OUT_OF_INDEXES;
        s = (LONG)fresh;
        /* Two threads may race the alloc; the loser frees its slot. */
        if (__sync_val_compare_and_swap(&gs_slot, (LONG)-1, s) != -1) {
            TlsFree((DWORD)s);
            s = gs_slot;
        }
    }
    return (DWORD)s;
}

static struct gs_emutls_table *gs_thread_table(DWORD slot, size_t need)
{
    struct gs_emutls_table *t = TlsGetValue(slot);
    struct gs_emutls_table *grown;
    size_t cap, i;
    if (t && t->cap >= need) return t;
    cap = t ? t->cap : 8;
    while (cap < need) cap *= 2;
    grown = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                      sizeof(*grown) + cap * sizeof(void *));
    if (!grown) return t; /* keep serving the old table on OOM */
    if (t)
        for (i = 0; i < t->cap; i++) grown->items[i] = t->items[i];
    grown->cap = cap;
    if (!TlsSetValue(slot, grown)) return t;
    return grown;
}

void *__emutls_get_address(void *control)
{
    struct gs_emutls_control *c = control;
    struct gs_emutls_table *t;
    DWORD slot;
    void *p;
    const unsigned char *src;
    unsigned char *dst;
    unsigned long long i;

    if (c->index == 0) {
        /* Issue an index atomically; a racer keeps the winner's value. */
        size_t next = (size_t)__sync_add_and_fetch(&gs_next_index, 1);
        __sync_val_compare_and_swap(&c->index, (size_t)0, next);
    }
    slot = gs_emutls_slot();
    if (slot == TLS_OUT_OF_INDEXES) return 0;
    t = gs_thread_table(slot, (size_t)c->index + 1);
    if (!t) return 0;
    p = t->items[c->index];
    if (!p) {
        p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                      (size_t)c->size);
        if (!p) return 0;
        if (c->templ) {
            src = c->templ;
            dst = p;
            for (i = 0; i < c->size; i++) dst[i] = src[i];
        }
        t->items[c->index] = p;
    }
    return p;
}

/* The lock-owner identity of stdio/file.c until Task 6 wires the real
 * gs_tcb (os/windows/pthread.c): the thread id is unique among live
 * threads, and every file lock is held and released inside one call
 * chain, so a recycled id cannot alias a held lock. */
void *__gs_tcb_self(void) {
    return (void *)(size_t)GetCurrentThreadId();
}
