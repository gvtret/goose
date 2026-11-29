#include <pthread.h>

#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <errno.h>

#include "core/lock.h"
#include "internal.h"
#include "tcb.h"

/*
 * Errors are reported as positive return values, as POSIX requires; the
 * errno value is not part of the contract. The stack allocator below can
 * still leave errno set behind it, exactly as a failing mmap does.
 */
#define GS_EAGAIN 11
#define GS_EDEADLK 35

/* clone flag bits, as in linux/sched.h. */
#define GS_CLONE_VM 0x00000100
#define GS_CLONE_FS 0x00000200
#define GS_CLONE_FILES 0x00000400
#define GS_CLONE_SIGHAND 0x00000800
#define GS_CLONE_THREAD 0x00010000
#define GS_CLONE_SYSVSEM 0x00040000
#define GS_CLONE_SETTLS 0x00080000
#define GS_CLONE_PARENT_SETTID 0x00100000
#define GS_CLONE_CHILD_SETTID 0x01000000
#define GS_CLONE_CHILD_CLEARTID 0x00200000

/* A thread starts with the parent's memory, file table, signal handlers
 * and one shared address space; SETTLS gives it its own thread pointer:
 * the TCB on x86-64 (variant 2), the mapping base whose first word names
 * the TCB on aarch64 (variant 1). SETTID and CLEARTID make ctid carry
 * the tid for the whole life. PARENT_SETTID stores the tid in the
 * parent before clone returns, so a join that follows the create never
 * mistakes the still-zero ctid for an exit. */
#define GS_THREAD_FLAGS                                                       \
    (GS_CLONE_VM | GS_CLONE_FS | GS_CLONE_FILES | GS_CLONE_SIGHAND |         \
     GS_CLONE_THREAD | GS_CLONE_SYSVSEM | GS_CLONE_SETTLS |                   \
     GS_CLONE_PARENT_SETTID | GS_CLONE_CHILD_SETTID |                         \
     GS_CLONE_CHILD_CLEARTID)

/* futex operation: the kernel's CLEARTID wake uses the shared queue. */
#define GS_FUTEX_WAIT 0

/* The default worker stack, and the POSIX minimum setstacksize accepts. */
#define GS_DEFAULT_STACK_SIZE (8ul * 1024ul * 1024ul)
#define GS_MIN_STACK_SIZE 16384ul

/*
 * Serializes the exit path's "detach? then enqueue" decision with
 * pthread_detach. A plain flag load on either side would leave a window
 * where both or neither side releases the TCB: one side frees memory the
 * other is about to link into the deferred list.
 */
static gs_lock gs_exit_lock;

static size_t page_size(void) {
    long value = sysconf(_SC_PAGESIZE);
    return value > 0 ? (size_t)value : 4096;
}

int pthread_attr_init(pthread_attr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    attr->stacksize = GS_DEFAULT_STACK_SIZE;
    attr->detachstate = PTHREAD_CREATE_JOINABLE;
    attr->stackaddr = 0;
    return 0;
}

int pthread_attr_destroy(pthread_attr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    attr->stacksize = 0;
    attr->detachstate = PTHREAD_CREATE_JOINABLE;
    attr->stackaddr = 0;
    return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate) {
    if (!attr || (detachstate != PTHREAD_CREATE_JOINABLE &&
                  detachstate != PTHREAD_CREATE_DETACHED)) {
        return EINVAL;
    }
    attr->detachstate = detachstate;
    return 0;
}

int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stacksize) {
    if (!attr || stacksize < GS_MIN_STACK_SIZE) {
        return EINVAL;
    }
    attr->stacksize = stacksize;
    return 0;
}

int pthread_attr_getstacksize(const pthread_attr_t *attr, size_t *stacksize) {
    if (!attr || !stacksize) {
        return EINVAL;
    }
    *stacksize = attr->stacksize;
    return 0;
}

void __gs_tcb_wait_exit(struct gs_tcb *tcb) {
    /*
     * CLEARTID zeroes ctid at the very end of the thread and wakes this
     * queue. The value handed to FUTEX_WAIT must be the one the loop just
     * tested: re-reading it would let the kernel store the zero first and
     * then futex would sleep on zero, which never changes again, losing
     * the wakeup and hanging the waiter. A changed word makes the kernel
     * return EAGAIN instead, and the loop tests it again.
     */
    int tid;

    while ((tid = __atomic_load_n(&tcb->ctid, __ATOMIC_ACQUIRE)) != 0) {
        __gs_syscall6(SYS_futex, (long)(void *)&tcb->ctid, GS_FUTEX_WAIT,
                      tid, 0, 0, 0);
    }
}

void __gs_thread_release(struct gs_tcb *tcb) {
    if (!tcb) {
        return;
    }
    if (tcb->stack_lo) {
        munmap((void *)(uintptr_t)tcb->stack_lo,
               (size_t)(tcb->stack_hi - tcb->stack_lo));
    }
    __gs_tls_tcb_free(tcb);
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg) {
    size_t stack_size = attr ? attr->stacksize : GS_DEFAULT_STACK_SIZE;
    int detachstate = attr ? attr->detachstate : PTHREAD_CREATE_JOINABLE;
    size_t page = page_size();
    size_t usable;
    size_t total;
    void *base;
    struct gs_tcb *tcb;
    long tid;

    if (!thread || !start_routine) {
        return EINVAL;
    }
    if (detachstate != PTHREAD_CREATE_JOINABLE &&
        detachstate != PTHREAD_CREATE_DETACHED) {
        return EINVAL;
    }
    if (stack_size < GS_MIN_STACK_SIZE || stack_size > SIZE_MAX - page) {
        return EINVAL;
    }
    /* Reap the stacks of detached threads that have finished. */
    __gs_deferred_drain();

    usable = (stack_size + page - 1u) & ~(page - 1u);
    if (usable > SIZE_MAX - page) {
        return GS_EAGAIN;
    }
    total = usable + page;

    base = mmap(0, total, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        return GS_EAGAIN;
    }
    /* The stack grows down: the lowest page is the guard. */
    if (mprotect(base, page, PROT_NONE)) {
        munmap(base, total);
        return GS_EAGAIN;
    }

    tcb = __gs_tls_tcb_new();
    if (!tcb) {
        munmap(base, total);
        return GS_EAGAIN;
    }
    tcb->stack_lo = (unsigned long)(uintptr_t)base;
    tcb->stack_hi = (unsigned long)(uintptr_t)base + total;
    tcb->detached = detachstate == PTHREAD_CREATE_DETACHED;

    tid = __gs_thread_start(start_routine, arg, tcb, GS_THREAD_FLAGS);
    if (tid <= 0) {
        __gs_thread_release(tcb);
        return tid < 0 ? (int)-tid : GS_EAGAIN;
    }
    *thread = tcb;
    return 0;
}

int pthread_join(pthread_t thread, void **retval) {
    struct gs_tcb *tcb = thread;

    if (!tcb) {
        return EINVAL;
    }
    if (tcb == (struct gs_tcb *)pthread_self()) {
        return GS_EDEADLK;
    }
    if (__atomic_load_n(&tcb->detached, __ATOMIC_ACQUIRE)) {
        return EINVAL;
    }
    __gs_tcb_wait_exit(tcb);
    if (retval) {
        *retval = tcb->result;
    }
    __gs_thread_release(tcb);
    return 0;
}

int pthread_detach(pthread_t thread) {
    struct gs_tcb *tcb = thread;
    int was_detached;

    if (!tcb) {
        return EINVAL;
    }
    /*
     * The exit path takes the same lock for its decision, so here either
     * the thread has not exited yet and will queue the memory when it
     * does, or it is already done touching the TCB.
     */
    gs_lock_acquire(&gs_exit_lock);
    if (tcb->exiting) {
        was_detached = tcb->detached;
        gs_lock_release(&gs_exit_lock);
        if (was_detached) {
            /* Already detached: the worker queued the memory itself. */
            return EINVAL;
        }
        /* The worker left through SYS_exit without queueing anything,
         * so the stack and the TLS block have no other owner. */
        __gs_tcb_wait_exit(tcb);
        __gs_thread_release(tcb);
        return 0;
    }
    if (tcb->detached) {
        gs_lock_release(&gs_exit_lock);
        return EINVAL;
    }
    /* Whoever runs the exit path after this sees the flag and queues. */
    tcb->detached = 1;
    gs_lock_release(&gs_exit_lock);
    return 0;
}

pthread_t pthread_self(void) {
    return (pthread_t)__gs_tcb_self();
}

int pthread_equal(pthread_t thread1, pthread_t thread2) {
    return thread1 == thread2;
}

void pthread_exit(void *retval) {
    struct gs_tcb *tcb = (struct gs_tcb *)__gs_tcb_self();

    if (tcb) {
        tcb->result = retval;
    }
    /*
     * Key destructors run while this thread still owns its stack and
     * TLS block: a destructor may call pthread_getspecific or
     * pthread_setspecific on the same key.
     */
    __gs_key_run_destructors(tcb);
    /*
     * The allocator cache lives in this thread's TLS block too, and the
     * block is unmapped once CLEARTID wakes the joiner. Return every
     * cached block now, after the destructors that may allocate and before
     * anything can release the block, so no class block is mapped away
     * still reachable only from this thread.
     */
    __gs_malloc_thread_cleanup();
    /* Release what earlier exits queued; the own record is pushed after
     * this so that the drain cannot unmap the stack we stand on. */
    __gs_deferred_drain();
    /*
     * The decision to enqueue and the exiting mark share one critical
     * section with pthread_detach: after it, this thread never touches
     * the TCB again, and the detach side knows whether a record exists.
     */
    gs_lock_acquire(&gs_exit_lock);
    if (tcb && tcb->detached) {
        __gs_deferred_push(tcb);
    }
    if (tcb) {
        tcb->exiting = 1;
    }
    gs_lock_release(&gs_exit_lock);
    /* SYS_exit ends only this thread; exit_group would kill the process. */
    __gs_syscall6(SYS_exit, 0, 0, 0, 0, 0, 0);
    for (;;) {
    }
}
