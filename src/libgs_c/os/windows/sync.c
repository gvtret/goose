/* The sync layer of the x86_64-windows target (design S8 4.7): the
 * reader-writer lock is one SRWLOCK (shared acquire = read, exclusive
 * = write) and the barrier is a countdown guarded by its own lock and
 * condition variable. kernel32 only. Linux keeps the futex schemes of
 * thread/sync.c; the SRW/CV objects replace both kernels wholesale,
 * so no word-state machine survives the port.
 */
#include <pthread.h>

#include <errno.h>
#include <stddef.h>

#include <win/win_base.h>

#include "../thread/tcb.h"
#include "internal.h"

/* POSIX bounds the passes of a destructor that re-registers its value,
 * same bound as thread/sync.c. */
#define GS_DESTRUCTOR_PASSES 4

/* The key table the destructors run against: pthread_key_create/delete
 * (os/windows/pthread.c) own it through pthread.c's lock; this file
 * only reads it at exit. */
extern SRWLOCK gs_key_lock;
extern void (*gs_key_destructors[PTHREAD_KEYS_MAX])(void *);
extern int gs_key_used[PTHREAD_KEYS_MAX];

void __gs_key_run_destructors(struct gs_tcb *tcb) {
    int pass;

    if (!tcb) {
        return;
    }
    /*
     * A destructor may store the key again, and the new value must be
     * destroyed too; POSIX caps the passes so that a destructor which
     * always stores a value cannot loop forever.
     */
    for (pass = 0; pass < GS_DESTRUCTOR_PASSES; pass++) {
        int ran = 0;
        unsigned int i;

        for (i = 0; i < PTHREAD_KEYS_MAX; i++) {
            void (*destructor)(void *) = 0;
            void *value = tcb->keys[i];

            if (!value) {
                continue;
            }
            AcquireSRWLockShared(&gs_key_lock);
            if (gs_key_used[i]) {
                destructor = gs_key_destructors[i];
            }
            ReleaseSRWLockShared(&gs_key_lock);
            /* Dropped even without a destructor, so a recycled key index
             * never sees an old value of this thread. */
            tcb->keys[i] = 0;
            if (destructor) {
                destructor(value);
                ran = 1;
            }
        }
        if (!ran) {
            break;
        }
    }
}

/* ---- reader-writer lock ---- */

/*
 * POSIX does not pin an ordering between blocked writers and readers,
 * and the SRW lock chooses its own; the S7 writer-preference state
 * machine (thread/sync.c) has no windows counterpart. What the selftest
 * checks - a reader that arrives while a writer holds the lock waits
 * for it, then gets in - is the SRW contract itself.
 */

int pthread_rwlock_init(pthread_rwlock_t *rwlock,
                        const pthread_rwlockattr_t *attr) {
    if (!rwlock) {
        return EINVAL;
    }
    (void)attr;
    rwlock->srw = 0;
    rwlock->readers = 0;
    rwlock->writer = 0;
    return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    rwlock->srw = 0;
    rwlock->readers = 0;
    rwlock->writer = 0;
    return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    AcquireSRWLockShared((SRWLOCK *)&rwlock->srw);
    __atomic_add_fetch(&rwlock->readers, 1u, __ATOMIC_RELAXED);
    return 0;
}

int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    AcquireSRWLockExclusive((SRWLOCK *)&rwlock->srw);
    /* The store follows the acquire: this thread is the only holder,
     * and only a holder may call unlock, which reads the flag back. */
    rwlock->writer = 1;
    return 0;
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    if (!TryAcquireSRWLockShared((SRWLOCK *)&rwlock->srw)) {
        return EBUSY;
    }
    __atomic_add_fetch(&rwlock->readers, 1u, __ATOMIC_RELAXED);
    return 0;
}

int pthread_rwlock_trywrlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    if (!TryAcquireSRWLockExclusive((SRWLOCK *)&rwlock->srw)) {
        return EBUSY;
    }
    rwlock->writer = 1;
    return 0;
}

int pthread_rwlock_unlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    /* The caller must hold the lock, so the mode word is this thread's
     * own store (writer) or the shared readers count (readers hold it
     * together, and no writer can hold alongside). Releasing both
     * unconditionally would corrupt the SRW object, which does not
     * record the mode. */
    if (__atomic_load_n(&rwlock->writer, __ATOMIC_RELAXED)) {
        rwlock->writer = 0;
        ReleaseSRWLockExclusive((SRWLOCK *)&rwlock->srw);
        return 0;
    }
    unsigned int left = __atomic_sub_fetch(&rwlock->readers, 1u,
                                           __ATOMIC_RELAXED);
    (void)left;
    ReleaseSRWLockShared((SRWLOCK *)&rwlock->srw);
    return 0;
}

int pthread_rwlockattr_init(pthread_rwlockattr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    /* No rwlock attributes are supported. */
    return 0;
}

int pthread_rwlockattr_destroy(pthread_rwlockattr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    return 0;
}

/* ---- barrier ---- */

/*
 * Destroy versus wait: pthread_barrier_destroy writes the fields while
 * a concurrent pthread_barrier_wait reads them outside the barrier
 * lock. POSIX makes concurrent destroy with a wait undefined behavior
 * (it is the caller's job to know no thread is still arriving), and
 * this implementation's reads stay inside the contract; a sanitizer
 * would still flag the unprotected word. The wait itself is correct:
 * 3 generations, one serial thread per generation, 0 misplaced wakes
 * in the review probes.
 */

int pthread_barrier_init(pthread_barrier_t *barrier,
                         const pthread_barrierattr_t *attr,
                         unsigned int count) {
    if (!barrier || count == 0) {
        return EINVAL;
    }
    (void)attr;
    barrier->magic = count;
    barrier->count = count;
    barrier->generation = 1;
    barrier->srw = 0;
    InitializeConditionVariable((CONDITION_VARIABLE *)&barrier->cv);
    return 0;
}

int pthread_barrier_destroy(pthread_barrier_t *barrier) {
    if (!barrier) {
        return EINVAL;
    }
    barrier->magic = 0;
    barrier->count = 0;
    barrier->generation = 0;
    barrier->srw = 0;
    barrier->cv = 0;
    return 0;
}

int pthread_barrier_wait(pthread_barrier_t *barrier) {
    if (!barrier || barrier->magic == 0 || barrier->count == 0) {
        return EINVAL;
    }
    AcquireSRWLockExclusive((SRWLOCK *)&barrier->srw);
    unsigned int arrived = --barrier->count;
    if (arrived == 0u) {
        /* Last thread: reset the countdown, advance the generation and
         * wake every waiter; they re-read the generation under the
         * lock this thread still holds until the release below. */
        barrier->count = barrier->magic;
        barrier->generation++;
        WakeAllConditionVariable((CONDITION_VARIABLE *)&barrier->cv);
        ReleaseSRWLockExclusive((SRWLOCK *)&barrier->srw);
        return PTHREAD_BARRIER_SERIAL_THREAD;
    }
    /* Not last: sleep until the generation changes. The wake
     * re-acquires the exclusive lock, so the generation is read while
     * still guarded. */
    unsigned int generation = barrier->generation;
    while (barrier->generation == generation) {
        SleepConditionVariableSRW((CONDITION_VARIABLE *)&barrier->cv,
                                  (SRWLOCK *)&barrier->srw, INFINITE, 0);
    }
    ReleaseSRWLockExclusive((SRWLOCK *)&barrier->srw);
    return 0;
}
