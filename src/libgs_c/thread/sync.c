#include <pthread.h>
#include <time.h>

#include <errno.h>
#include <stddef.h>
#include <sys/syscall.h>

#include "core/lock.h"
#include "internal.h"
#include "tcb.h"

/*
 * Mutexes, condition variables, once control and thread-specific data.
 *
 * The first three sleep in the kernel's futex queue and keep their
 * whole state in the object, so a statically initialized object needs
 * no constructor: the layouts and the zero values are in pthread.h.
 * Keys are plain indices: the destructor table is global, the values
 * live in each thread's TCB.
 *
 * Errors are positive return values, as POSIX requires; errno is not
 * the error channel. EINVAL, EAGAIN, EBUSY and ETIMEDOUT are the
 * values the API reports.
 */

/* futex operations and flags, as in linux/futex.h. */
#define GS_FUTEX_WAIT 0
#define GS_FUTEX_WAKE 1
#define GS_FUTEX_WAIT_BITSET 9
#define GS_FUTEX_CLOCK_REALTIME 256
#define GS_FUTEX_BITSET_MATCH_ANY 0xffffffff

/* A wake with this count releases every waiter on the word. */
#define GS_FUTEX_WAKE_ALL 0x7fffffff

/* The mutex word states, as documented in pthread.h. */
#define GS_MUTEX_UNLOCKED 0
#define GS_MUTEX_LOCKED 1
#define GS_MUTEX_CONTENDED 2

/* Once states: idle, one thread runs the initializer, it has run. */
#define GS_ONCE_IDLE 0
#define GS_ONCE_RUNNING 1
#define GS_ONCE_DONE 2

/* POSIX bounds the passes of a destructor that re-registers its value. */
#define GS_DESTRUCTOR_PASSES 4

/* The key table: one destructor and one used flag per key index. The
 * flags, not the pointers, tell a free slot from a key that was
 * created without a destructor. */
static gs_lock gs_key_lock;
static void (*gs_key_destructors[PTHREAD_KEYS_MAX])(void *);
static int gs_key_used[PTHREAD_KEYS_MAX];

int pthread_mutex_init(pthread_mutex_t *mutex, const void *attr) {
    /* Mutex attributes (robust, recursive, error-checking) do not exist
     * in this ABI, so attr can only be NULL. */
    (void)attr;
    if (!mutex) {
        return EINVAL;
    }
    __atomic_store_n(&mutex->word, GS_MUTEX_UNLOCKED, __ATOMIC_RELEASE);
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex) {
    if (!mutex) {
        return EINVAL;
    }
    /* Destroying a mutex another thread holds or waits on is a program
     * error; like POSIX, this call does not try to detect it. */
    __atomic_store_n(&mutex->word, GS_MUTEX_UNLOCKED, __ATOMIC_RELEASE);
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex) {
    int expected;

    if (!mutex) {
        return EINVAL;
    }
    expected = GS_MUTEX_UNLOCKED;
    /* The uncontended path is one compare-and-swap and no syscall. */
    if (__atomic_compare_exchange_n(&mutex->word, &expected,
                                    GS_MUTEX_LOCKED, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return 0;
    }
    /*
     * The mutex is held. Announce a waiter by leaving the word at 2: an
     * exchange that reads 0 means the holder released it in the
     * meantime, and the exchange itself made the mutex ours. Any other
     * value means a holder still exists, so sleep until the word
     * changes; the value passed to FUTEX_WAIT is the one just
     * exchanged, so a release between the exchange and the syscall
     * returns EAGAIN instead of a lost wakeup.
     */
    for (;;) {
        int old = __atomic_exchange_n(&mutex->word, GS_MUTEX_CONTENDED,
                                      __ATOMIC_ACQUIRE);
        if (old == GS_MUTEX_UNLOCKED) {
            return 0;
        }
        __gs_syscall6(SYS_futex, (long)(void *)&mutex->word, GS_FUTEX_WAIT,
                      GS_MUTEX_CONTENDED, 0, 0, 0);
    }
}

int pthread_mutex_trylock(pthread_mutex_t *mutex) {
    int expected;

    if (!mutex) {
        return EINVAL;
    }
    expected = GS_MUTEX_UNLOCKED;
    if (__atomic_compare_exchange_n(&mutex->word, &expected,
                                    GS_MUTEX_LOCKED, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return 0;
    }
    return EBUSY;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex) {
    int old;

    if (!mutex) {
        return EINVAL;
    }
    /*
     * The exchange releases the mutex and hands back the value it
     * removed; only 2 means a waiter advertised itself and may be
     * asleep, so an uncontended unlock makes no syscall. Waking one is
     * enough: the woken waiter re-examines the word, and a fresh lock
     * attempt that takes the mutex first leaves the rest asleep until
     * the next unlock.
     */
    old = __atomic_exchange_n(&mutex->word, GS_MUTEX_UNLOCKED,
                              __ATOMIC_RELEASE);
    if (old == GS_MUTEX_CONTENDED) {
        __gs_syscall6(SYS_futex, (long)(void *)&mutex->word, GS_FUTEX_WAKE,
                      1, 0, 0, 0);
    }
    return 0;
}

int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr) {
    if (!cond) {
        return EINVAL;
    }
    if (attr && attr->clockid != CLOCK_REALTIME &&
        attr->clockid != CLOCK_MONOTONIC) {
        return EINVAL;
    }
    __atomic_store_n(&cond->seq, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&cond->waiters, 0u, __ATOMIC_RELEASE);
    cond->clockid = attr ? attr->clockid : CLOCK_REALTIME;
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond) {
    if (!cond) {
        return EINVAL;
    }
    /*
     * Destroying a condvar another thread waits on is a program error,
     * and this call does not try to detect it; the object goes back to
     * the state its initializer gives it.
     */
    __atomic_store_n(&cond->seq, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&cond->waiters, 0u, __ATOMIC_RELEASE);
    cond->clockid = CLOCK_REALTIME;
    return 0;
}

/*
 * The common prefix of both waits: read the sequence before counting as
 * a waiter and releasing the mutex. A signal after the read advances
 * the word, so the FUTEX_WAIT carries the value just checked and
 * returns before sleeping. A signal before the read cannot be lost
 * either, because the signaller had to take the mutex the caller still
 * holds before it could change the predicate. The waits differ only in
 * the futex operation and, for timedwait, the absolute deadline.
 */
static void cond_waiter_begin(pthread_cond_t *cond, pthread_mutex_t *mutex,
                              unsigned int *seq) {
    *seq = __atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE);
    __atomic_add_fetch(&cond->waiters, 1u, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(mutex);
}

static void cond_waiter_end(pthread_cond_t *cond, pthread_mutex_t *mutex) {
    __atomic_sub_fetch(&cond->waiters, 1u, __ATOMIC_SEQ_CST);
    pthread_mutex_lock(mutex);
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) {
    unsigned int seq;
    int result = 0;

    if (!cond || !mutex) {
        return EINVAL;
    }
    cond_waiter_begin(cond, mutex, &seq);
    while (__atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) == seq) {
        long r = __gs_syscall6(SYS_futex, (long)(void *)&cond->seq,
                               GS_FUTEX_WAIT, (long)seq, 0, 0, 0);
        /* A spurious wake, a changed word (EAGAIN) or a signal (EINTR)
         * only sends the loop back to the word; any other failure is
         * fatal and is reported instead of retried forever. */
        if (r == -EINTR || r == -EAGAIN) {
            continue;
        }
        if (r < 0) {
            result = (int)-r;
            break;
        }
    }
    cond_waiter_end(cond, mutex);
    return result;
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *abstime) {
    unsigned int seq;
    long flags;
    int result = 0;

    if (!cond || !mutex || !abstime) {
        return EINVAL;
    }
    if (cond->clockid != CLOCK_REALTIME &&
        cond->clockid != CLOCK_MONOTONIC) {
        return EINVAL;
    }
    /*
     * The kernel rejects an out-of-range timespec on every call with
     * EINVAL, so validating it here is what lets the failure surface as
     * POSIX's EINVAL instead of an endless loop of failing syscalls.
     */
    if (abstime->tv_sec < 0 || abstime->tv_nsec < 0 ||
        abstime->tv_nsec >= 1000000000L) {
        return EINVAL;
    }
    /*
     * FUTEX_WAIT_BITSET reads the timeout as absolute. Without
     * FUTEX_CLOCK_REALTIME the kernel measures it on CLOCK_MONOTONIC;
     * the flag switches to CLOCK_REALTIME. The condvar's clock, which
     * pthread_condattr_setclock selected, therefore picks the
     * interpretation the caller built the deadline for.
     */
    flags = GS_FUTEX_WAIT_BITSET;
    if (cond->clockid == CLOCK_REALTIME) {
        flags |= GS_FUTEX_CLOCK_REALTIME;
    }
    cond_waiter_begin(cond, mutex, &seq);
    while (__atomic_load_n(&cond->seq, __ATOMIC_ACQUIRE) == seq) {
        long r = __gs_syscall6(SYS_futex, (long)(void *)&cond->seq, flags,
                               (long)seq, (long)(const void *)abstime, 0,
                               GS_FUTEX_BITSET_MATCH_ANY);
        if (r == -ETIMEDOUT) {
            result = ETIMEDOUT;
            break;
        }
        if (r == -EINTR || r == -EAGAIN) {
            /* A signal or a changed word: recheck the word and wait
             * again with the same absolute deadline. */
            continue;
        }
        if (r < 0) {
            /* Any other failure is returned, not retried: looping on
             * EINVAL or EFAULT would stay here with the mutex released
             * forever. */
            result = (int)-r;
            break;
        }
    }
    cond_waiter_end(cond, mutex);
    return result;
}

int pthread_cond_signal(pthread_cond_t *cond) {
    if (!cond) {
        return EINVAL;
    }
    /*
     * Advance the sequence first and read the waiter count after: a
     * waiter that reads the old value and counts itself after the
     * wake decision sees the new value and does not sleep.
     */
    __atomic_add_fetch(&cond->seq, 1u, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&cond->waiters, __ATOMIC_SEQ_CST) != 0) {
        __gs_syscall6(SYS_futex, (long)(void *)&cond->seq, GS_FUTEX_WAKE,
                      1, 0, 0, 0);
    }
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond) {
    if (!cond) {
        return EINVAL;
    }
    /* One advance covers every waiter: each re-reads the same word. */
    __atomic_add_fetch(&cond->seq, 1u, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&cond->waiters, __ATOMIC_SEQ_CST) != 0) {
        __gs_syscall6(SYS_futex, (long)(void *)&cond->seq, GS_FUTEX_WAKE,
                      GS_FUTEX_WAKE_ALL, 0, 0, 0);
    }
    return 0;
}

int pthread_condattr_init(pthread_condattr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    attr->clockid = CLOCK_REALTIME;
    return 0;
}

int pthread_condattr_destroy(pthread_condattr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    attr->clockid = CLOCK_REALTIME;
    return 0;
}

int pthread_condattr_setclock(pthread_condattr_t *attr, int clockid) {
    if (!attr) {
        return EINVAL;
    }
    /* Only the two clocks the futex deadline accepts. */
    if (clockid != CLOCK_REALTIME && clockid != CLOCK_MONOTONIC) {
        return EINVAL;
    }
    attr->clockid = clockid;
    return 0;
}

int pthread_once(pthread_once_t *once_control, void (*init_routine)(void)) {
    int state;

    if (!once_control || !init_routine) {
        return EINVAL;
    }
    /* A caller after completion answers from one load, no syscall. */
    if (__atomic_load_n(once_control, __ATOMIC_ACQUIRE) == GS_ONCE_DONE) {
        return 0;
    }
    /*
     * The winner of the idle-to-running swap runs the initializer. The
     * others sleep while the word says running and return when it says
     * done. The state passed to FUTEX_WAIT is the one just loaded, so
     * a completion between the load and the syscall returns EAGAIN
     * instead of sleeping through the wake.
     */
    state = GS_ONCE_IDLE;
    if (__atomic_compare_exchange_n(once_control, &state, GS_ONCE_RUNNING,
                                    0, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE)) {
        init_routine();
        __atomic_store_n(once_control, GS_ONCE_DONE, __ATOMIC_RELEASE);
        __gs_syscall6(SYS_futex, (long)(void *)once_control, GS_FUTEX_WAKE,
                      GS_FUTEX_WAKE_ALL, 0, 0, 0);
        return 0;
    }
    for (;;) {
        state = __atomic_load_n(once_control, __ATOMIC_ACQUIRE);
        if (state == GS_ONCE_DONE) {
            return 0;
        }
        __gs_syscall6(SYS_futex, (long)(void *)once_control, GS_FUTEX_WAIT,
                      (long)state, 0, 0, 0);
    }
}

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *)) {
    unsigned int i;

    if (!key) {
        return EINVAL;
    }
    gs_lock_acquire(&gs_key_lock);
    for (i = 0; i < PTHREAD_KEYS_MAX; i++) {
        if (!__atomic_load_n(&gs_key_used[i], __ATOMIC_RELAXED)) {
            __atomic_store_n(&gs_key_destructors[i], destructor,
                             __ATOMIC_RELEASE);
            __atomic_store_n(&gs_key_used[i], 1, __ATOMIC_RELEASE);
            gs_lock_release(&gs_key_lock);
            *key = i;
            return 0;
        }
    }
    gs_lock_release(&gs_key_lock);
    return EAGAIN;
}

int pthread_key_delete(pthread_key_t key) {
    if (key >= PTHREAD_KEYS_MAX) {
        return EINVAL;
    }
    gs_lock_acquire(&gs_key_lock);
    if (!__atomic_load_n(&gs_key_used[key], __ATOMIC_RELAXED)) {
        gs_lock_release(&gs_key_lock);
        return EINVAL;
    }
    /*
     * The key's destructor never runs again. Values other threads
     * already stored stay in their TCBs, which is what other pthread
     * implementations do too: use of a deleted key is undefined, and a
     * later reuse of the index cannot tell an old value from its own.
     */
    __atomic_store_n(&gs_key_destructors[key], 0, __ATOMIC_RELEASE);
    __atomic_store_n(&gs_key_used[key], 0, __ATOMIC_RELEASE);
    gs_lock_release(&gs_key_lock);
    return 0;
}

void *pthread_getspecific(pthread_key_t key) {
    pthread_t self;

    if (key >= PTHREAD_KEYS_MAX) {
        return 0;
    }
    if (!__atomic_load_n(&gs_key_used[key], __ATOMIC_ACQUIRE)) {
        return 0;
    }
    self = pthread_self();
    return self ? self->keys[key] : 0;
}

int pthread_setspecific(pthread_key_t key, const void *value) {
    pthread_t self;

    if (key >= PTHREAD_KEYS_MAX) {
        return EINVAL;
    }
    if (!__atomic_load_n(&gs_key_used[key], __ATOMIC_ACQUIRE)) {
        return EINVAL;
    }
    self = pthread_self();
    if (!self) {
        return EINVAL;
    }
    self->keys[key] = (void *)value;
    return 0;
}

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
            if (__atomic_load_n(&gs_key_used[i], __ATOMIC_ACQUIRE)) {
                destructor = __atomic_load_n(&gs_key_destructors[i],
                                             __ATOMIC_ACQUIRE);
            }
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

/*
 * Reader-writer locks: writer-preference. word 0 holds the lock state
 * (0 unlocked, 1 writer-locked, 2 readers-locked, 3 pending-writer),
 * word 1 holds the reader count. A pending writer blocks new readers.
 * Layout and zero-initialized state: all zeros = unlocked, zero readers.
 */

#define GS_RWLOCK_UNLOCKED 0
#define GS_RWLOCK_WRITER 1
#define GS_RWLOCK_READERS 2

int pthread_rwlock_init(pthread_rwlock_t *rwlock, const pthread_rwlockattr_t *attr) {
    if (!rwlock) {
        return EINVAL;
    }
    (void)attr;
    rwlock->word[0] = GS_RWLOCK_UNLOCKED;
    rwlock->word[1] = 0;
    return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    rwlock->word[0] = GS_RWLOCK_UNLOCKED;
    rwlock->word[1] = 0;
    return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    for (;;) {
        /* Fast path: unlocked with no pending writer. */
        int old = rwlock->word[0];
        if (old == GS_RWLOCK_UNLOCKED) {
            if (__atomic_compare_exchange_n(&rwlock->word[0], &old,
                                            GS_RWLOCK_READERS, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                rwlock->word[1] = 1;
                return 0;
            }
            continue;
        }
        if (old == GS_RWLOCK_READERS) {
            if (__atomic_compare_exchange_n(&rwlock->word[0], &old,
                                            GS_RWLOCK_READERS, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                __atomic_add_fetch(&rwlock->word[1], 1, __ATOMIC_RELAXED);
                return 0;
            }
            continue;
        }
        /* A writer holds the lock: sleep on the current value and retry
         * when the unlock changes it. A reader never mutates the word,
         * so a pending writer is never lost and the writer's own unlock
         * always sees the state it wrote. */
        long r = __gs_syscall6(SYS_futex, (long)(void *)&rwlock->word[0],
                               GS_FUTEX_WAIT, (long)old, 0, 0, 0);
        if (r < 0 && r != -EINTR && r != -EAGAIN) {
            return (int)-r;
        }
    }
}

int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    for (;;) {
        int old = rwlock->word[0];
        if (old == GS_RWLOCK_UNLOCKED) {
            if (__atomic_compare_exchange_n(&rwlock->word[0], &old,
                                            GS_RWLOCK_WRITER, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                return 0;
            }
            continue;
        }
        /* A writer holds the lock or readers hold it: sleep on the
         * current value and retry when it changes. The state is never
         * mutated by a waiter, so no owner loses its own unlock. */
        long r = __gs_syscall6(SYS_futex, (long)(void *)&rwlock->word[0],
                               GS_FUTEX_WAIT, (long)old, 0, 0, 0);
        if (r < 0 && r != -EINTR && r != -EAGAIN) {
            return (int)-r;
        }
    }
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    int old = GS_RWLOCK_UNLOCKED;
    if (__atomic_compare_exchange_n(&rwlock->word[0], &old,
                                    GS_RWLOCK_READERS, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        rwlock->word[1] = 1;
        return 0;
    }
    old = GS_RWLOCK_READERS;
    if (__atomic_compare_exchange_n(&rwlock->word[0], &old,
                                    GS_RWLOCK_READERS, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        __atomic_add_fetch(&rwlock->word[1], 1, __ATOMIC_RELAXED);
        return 0;
    }
    return EBUSY;
}

int pthread_rwlock_trywrlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    int old = GS_RWLOCK_UNLOCKED;
    if (__atomic_compare_exchange_n(&rwlock->word[0], &old,
                                    GS_RWLOCK_WRITER, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return 0;
    }
    return EBUSY;
}

int pthread_rwlock_unlock(pthread_rwlock_t *rwlock) {
    if (!rwlock) {
        return EINVAL;
    }
    int old = rwlock->word[0];
    if (old == GS_RWLOCK_WRITER) {
        rwlock->word[0] = GS_RWLOCK_UNLOCKED;
        /* Readers and possibly a writer slept on the word while it was
         * locked; the unlock above changed it, so a wake is required
         * whether or not a reader count survived. */
        __gs_syscall6(SYS_futex, (long)(void *)&rwlock->word[0],
                      GS_FUTEX_WAKE, GS_FUTEX_WAKE_ALL, 0, 0, 0);
        return 0;
    }
    if (old == GS_RWLOCK_READERS) {
        int readers = __atomic_sub_fetch(&rwlock->word[1], 1, __ATOMIC_RELEASE);
        if (readers == 0) {
            rwlock->word[0] = GS_RWLOCK_UNLOCKED;
            __gs_syscall6(SYS_futex, (long)(void *)&rwlock->word[0],
                          GS_FUTEX_WAKE, GS_FUTEX_WAKE_ALL, 0, 0, 0);
        }
        return 0;
    }
    return EINVAL;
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

/*
 * Barrier: a simple countdown barrier where the last thread to arrive
 * wakes all others and bumps the generation word. Layout:
 *   word 0: expected count (from init, unchanged)
 *   word 1: remaining arrivals
 *   word 2: generation counter (bumped on each full pass)
 */

int pthread_barrier_init(pthread_barrier_t *barrier,
                         const pthread_barrierattr_t *attr, unsigned int count) {
    if (!barrier || count == 0) {
        return EINVAL;
    }
    (void)attr;
    barrier->magic = count;
    barrier->count = count;
    barrier->generation = 1;
    barrier->spare = 0;
    return 0;
}

int pthread_barrier_destroy(pthread_barrier_t *barrier) {
    if (!barrier) {
        return EINVAL;
    }
    barrier->magic = 0;
    barrier->count = 0;
    barrier->generation = 0;
    barrier->spare = 0;
    return 0;
}

int pthread_barrier_wait(pthread_barrier_t *barrier) {
    if (!barrier || barrier->magic == 0 || barrier->count == 0) {
        return EINVAL;
    }
    unsigned int generation = barrier->generation;
    unsigned int arrived = __atomic_sub_fetch(&barrier->count, 1u,
                                              __ATOMIC_ACQ_REL);
    if (arrived == 0u) {
        /* Last thread: reset count and advance generation, wake all. */
        barrier->count = barrier->magic;
        __atomic_add_fetch(&barrier->generation, 1u, __ATOMIC_RELEASE);
        __gs_syscall6(SYS_futex, (long)(void *)&barrier->generation,
                      GS_FUTEX_WAKE, GS_FUTEX_WAKE_ALL, 0, 0, 0);
        return PTHREAD_BARRIER_SERIAL_THREAD;
    }
    /* Not last: wait until generation changes. */
    for (;;) {
        long r = __gs_syscall6(SYS_futex, (long)(void *)&barrier->generation,
                               GS_FUTEX_WAIT, (long)generation, 0, 0, 0);
        if (r == -EINTR || r == -EAGAIN) {
            continue;
        }
        if (r < 0) {
            return (int)-r;
        }
        break;
    }
    return 0;
}
