#include <pthread.h>

#include <stddef.h>
#include <stdint.h>

#include <errno.h>

#include "tcb.h"

/*
 * The stack a thread already runs on, for the runtime that has to
 * measure it: the main thread's bounds were recorded by __gs_start_c
 * from crt0's stack top and RLIMIT_STACK, a worker's by pthread_create
 * from its mmap block. A thread whose TCB carries no bounds cannot be
 * described and is reported as invalid.
 */

int pthread_getattr_np(pthread_t thread, pthread_attr_t *attr) {
    const struct gs_tcb *tcb = thread;
    unsigned long lo;
    unsigned long hi;

    if (!tcb || !attr) {
        return EINVAL;
    }
    /*
     * The bounds are written once, before the thread can run anything:
     * pthread_create sets them before clone, __gs_start_c before main.
     * A running thread therefore reads a settled pair without a lock.
     */
    lo = tcb->stack_lo;
    hi = tcb->stack_hi;
    if (lo == 0 || hi <= lo) {
        return EINVAL;
    }
    attr->stackaddr = (void *)(uintptr_t)lo;
    attr->stacksize = (size_t)(hi - lo);
    /* pthread_detach updates the flag, so read it atomically. */
    attr->detachstate = __atomic_load_n(&tcb->detached, __ATOMIC_ACQUIRE)
                            ? PTHREAD_CREATE_DETACHED
                            : PTHREAD_CREATE_JOINABLE;
    return 0;
}

int pthread_attr_getstack(const pthread_attr_t *attr, void **stackaddr,
                          size_t *stacksize) {
    if (!attr || !stackaddr || !stacksize) {
        return EINVAL;
    }
    *stackaddr = attr->stackaddr;
    *stacksize = attr->stacksize;
    return 0;
}

int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *detachstate) {
    if (!attr || !detachstate) {
        return EINVAL;
    }
    *detachstate = attr->detachstate;
    return 0;
}
