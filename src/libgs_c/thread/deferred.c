#include "tcb.h"

#include <stddef.h>

#include "core/lock.h"

/*
 * Stacks of detached threads cannot be freed by the thread itself, so
 * pthread_exit links the TCB into this list. Each drain takes one entry
 * off the list, waits for CLEARTID to prove the thread no longer touches
 * user memory, and only then unmaps the stack and the TLS block. Taking
 * the entry first means two drains never wait on or free the same TCB.
 */

static gs_lock gs_deferred_lock;
static struct gs_tcb *gs_deferred_head;
static struct gs_tcb *gs_deferred_tail;
static size_t gs_deferred_pending;
static size_t gs_deferred_enqueued;

void __gs_deferred_push(struct gs_tcb *tcb) {
    gs_lock_acquire(&gs_deferred_lock);
    tcb->deferred_next = 0;
    if (gs_deferred_tail) {
        gs_deferred_tail->deferred_next = tcb;
    } else {
        gs_deferred_head = tcb;
    }
    gs_deferred_tail = tcb;
    __atomic_add_fetch(&gs_deferred_pending, 1, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&gs_deferred_enqueued, 1, __ATOMIC_SEQ_CST);
    gs_lock_release(&gs_deferred_lock);
}

size_t __gs_deferred_count(void) {
    return __atomic_load_n(&gs_deferred_pending, __ATOMIC_SEQ_CST);
}

size_t __gs_deferred_total(void) {
    return __atomic_load_n(&gs_deferred_enqueued, __ATOMIC_SEQ_CST);
}

void __gs_deferred_drain(void) {
    for (;;) {
        struct gs_tcb *tcb;

        gs_lock_acquire(&gs_deferred_lock);
        tcb = gs_deferred_head;
        if (!tcb) {
            gs_lock_release(&gs_deferred_lock);
            return;
        }
        gs_deferred_head = tcb->deferred_next;
        if (!gs_deferred_head) {
            gs_deferred_tail = 0;
        }
        gs_lock_release(&gs_deferred_lock);

        /* The entry is ours now; the list is the only place another
         * drain could have found it. */
        __gs_tcb_wait_exit(tcb);
        __gs_thread_release(tcb);
        __atomic_sub_fetch(&gs_deferred_pending, 1, __ATOMIC_SEQ_CST);
    }
}
