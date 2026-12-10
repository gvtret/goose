#ifndef GS_TCB_H
#define GS_TCB_H

#include <stddef.h>

#include <pthread.h>

/*
 * The thread control block, private to libgs_c. Worker threads build the
 * same layout their thread pointer addresses.
 *
 * x86-64 runs TLS variant 2: the TCB sits immediately above the thread's
 * TLS block and %fs:0 points at it, so every TLS variable has a negative
 * offset from %fs.
 *
 * aarch64 runs variant 1 with a gap R = max(p_align, 16): the thread
 * pointer is the base of the mapping, the TLS image starts at TP + R
 * (the offset the linked code adds to TP), and the TCB follows the
 * image. The self-pointer lives at TP + 0, so __gs_tcb_self works the
 * same way from both. CLONE_SETTLS therefore receives TP, not the TCB.
 * Both targets compile with -ftls-model=local-exec, so no init image
 * lookup ever happens at run time.
 *
 * arch/x86_64/thread_start.S and arch/aarch64/thread_start.S read
 * tls_block at 8, stack_hi at 24, ctid at 32 and result at 40 by fixed
 * offsets: keep the first six fields in that order, on both
 * architectures.
 */
struct gs_tcb {
    struct gs_tcb *self;
    void *tls_block; /* mapping base: the thread pointer on aarch64 */
    size_t stack_lo, stack_hi;
    int ctid;
    void *result;
    /*
     * Monotonic per-record id (windows; linux uses it too for the
     * same reason): lock owners such as the stdio FILE lock key on it,
     * never on the record's address, because a detached thread's freed
     * record can be handed to the next pthread_create. Assigned on the
     * first __gs_tcb_id call by the owning thread alone; 0 means "not
     * assigned yet" and ids start at 1, so 0 stays the "no owner"
     * value.
     */
    unsigned long id;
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
#if defined(_WIN32)
    /*
     * The CreateThread HANDLE of a joinable windows worker: the joiner
     * waits on it and closes it; a detached worker's handle is closed
     * by its creator or detacher and this field is left 0, so exactly
     * one thread ever closes a handle. Linux keeps no handle at all:
     * its join waits on the kernel-cleared ctid.
     */
    void *win_handle;
    /* The start routine and its argument, parked here because the
     * trampoline's only CreateThread argument is the record. */
    void *(*win_start)(void *);
    void *win_arg;
    /* pthread_join's in-progress mark: a pthread_detach racing a wait
     * fails with EINVAL instead of closing the handle out from under
     * the waiter (the exit lock orders both). */
    int joining;
#endif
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
 * and installs the thread pointer (x86-64: %fs through arch_prctl,
 * aarch64: tpidr_el0); returns the TCB, or NULL when there is no TLS
 * image, in which case no thread pointer is set.
 */
void *__gs_tls_init(unsigned long stack_top);

/* The TLS image descriptor, or NULL when the program has no TLS. */
const struct gs_tls_image *__gs_tls_image(void);

/* The TCB of the calling thread, read through the thread pointer. */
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
 * Windows only (os/windows/pthread.c): install the thread record the
 * creator handed to the trampoline as the calling thread's gs_tcb. The
 * pointer lives in a __thread variable served by the emutls provider
 * (os/windows/emutls.c), so __gs_tcb_self reads it back without any
 * %fs/TEB access (spike Task 1: mingw compiles __thread into emutls
 * calls; native PE-TLS is unreachable).
 */
#if defined(_WIN32)
void __gs_tcb_install(struct gs_tcb *tcb);
#endif

/*
 * Run the destructors of the values the leaving thread stored under
 * pthread keys (sync.c). It runs before the exit decision, so a
 * destructor still sees the thread's stack and TLS block.
 */
void __gs_key_run_destructors(struct gs_tcb *tcb);

#endif
