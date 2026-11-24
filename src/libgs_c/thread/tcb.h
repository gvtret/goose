#ifndef GS_TCB_H
#define GS_TCB_H

#include <stddef.h>

#include <pthread.h>

/*
 * x86-64 TLS variant 2: the thread control block sits immediately above
 * the thread's TLS block and %fs:0 points at it, so every TLS variable
 * has a negative offset from %fs. Local-exec model only. This header is
 * private to libgs_c; worker threads build the same layout.
 *
 * arch/x86_64/thread_start.S reads stack_hi at 24, ctid at 32 and result
 * at 40 by fixed offsets: keep the first five fields in that order.
 */
struct gs_tcb {
    struct gs_tcb *self;
    void *tls_block;
    unsigned long stack_lo, stack_hi;
    int ctid;
    void *result;
    int detached;
    struct gs_tcb *deferred_next;   /* the deferred-free list link */
    /*
     * Set by the exit path under pthread's thread-state lock, in the same
     * critical section that decides whether to enqueue. pthread_detach
     * reads it to tell a thread past its exit decision (which never
     * touches the TCB again) from one that will still run that path.
     */
    int exiting;
    /*
     * Thread-specific data, one slot per key index: the values belong
     * to this thread alone and need no lock. The destructor table in
     * sync.c decides at exit which of them run.
     */
    void *keys[PTHREAD_KEYS_MAX];
};

_Static_assert(offsetof(struct gs_tcb, self) == 0, "TCB self offset");
_Static_assert(offsetof(struct gs_tcb, tls_block) == 8, "TCB tls_block offset");
_Static_assert(offsetof(struct gs_tcb, stack_lo) == 16, "TCB stack_lo offset");
_Static_assert(offsetof(struct gs_tcb, stack_hi) == 24, "TCB stack_hi offset");
_Static_assert(offsetof(struct gs_tcb, ctid) == 32, "TCB ctid offset");
_Static_assert(offsetof(struct gs_tcb, result) == 40, "TCB result offset");

/*
 * A program's PT_TLS header, kept for worker threads, which copy the
 * initial image into their own blocks.
 */
struct gs_tls_image {
    const void *vaddr;
    unsigned long filesz, memsz, align;
};

/*
 * Maps the main thread's TLS block and TCB, copies .tdata, zeroes .tbss
 * and sets %fs; returns the TCB, or NULL when there is no TLS image, in
 * which case %fs is left at 0 and arch_prctl is not called.
 */
void *__gs_tls_init(unsigned long stack_top);

/* The TLS image descriptor, or NULL when the program has no TLS. */
const struct gs_tls_image *__gs_tls_image(void);

/* The TCB of the calling thread, read from %fs:0. */
void *__gs_tcb_self(void);

/*
 * A worker's TLS block and TCB in one mapping, with a copy of .tdata
 * and a zeroed .tbss. Returns NULL with errno set on failure; stack
 * bounds and detachment belong to the caller.
 */
struct gs_tcb *__gs_tls_tcb_new(void);

/* Unmap the worker's TLS block and TCB; never call it for the main TCB. */
void __gs_tls_tcb_free(struct gs_tcb *tcb);

/* Unmap a worker's stack and TLS block, then forget the TCB. */
void __gs_thread_release(struct gs_tcb *tcb);

/* Block until the worker's kernel-cleared ctid reads zero. */
void __gs_tcb_wait_exit(struct gs_tcb *tcb);

/*
 * The only entry into the thread bootstrap: clone returns in both the
 * parent (tid) and the child, so the C caller cannot invoke the start
 * routine itself. On failure the parent gets the kernel's -errno.
 */
long __gs_thread_start(void *(*fn)(void *), void *arg, void *tcb, int flags);

/* Append the worker's TCB to the deferred-free list (detached exit). */
void __gs_deferred_push(struct gs_tcb *tcb);

/*
 * Run the destructors of the values the leaving thread stored under
 * pthread keys (sync.c). It runs before the exit decision, so a
 * destructor still sees the thread's stack and TLS block.
 */
void __gs_key_run_destructors(struct gs_tcb *tcb);

#endif
