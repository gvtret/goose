/* The pthread layer of the x86_64-windows target (design S8 4.7):
 * CreateThread for workers, WaitForSingleObject + CloseHandle for join,
 * SRWLOCK for mutexes and condition variables for cond. kernel32 only.
 *
 * Thread identity: pthread_t stays the gs_tcb record pointer of the
 * shared header. The record is HeapAlloc'd by pthread_create (or by
 * the first __gs_tcb_self on the main thread) and installed as the
 * worker's emutls-backed __thread pointer at trampoline entry, so
 * pthread_self() returns the same pointer the parent received and the
 * joiner can read result and keys from it. The record outlives the
 * thread until the joiner (or the detached exit path) frees it - that
 * is how the return value and the key values are handed over.
 *
 * The price of the heap record is that a detached thread frees it and
 * the allocator can hand the same address out again; lock owners
 * therefore key on a monotonic id per record (__gs_tcb_id in
 * thread/tls.c), never on address equality (stdio/file.c).
 *
 * Handle ownership: a worker's CreateThread HANDLE is closed exactly
 * once - by its creator (detached at create), by the detacher, or by
 * the joiner after the wait. pthread_join holds the join-in-progress
 * mark under the exit lock, so a concurrent pthread_detach fails with
 * EINVAL instead of closing the handle out from under the waiter.
 *
 * Errors are positive return values, as POSIX requires; errno is not
 * the error channel (the Linux layer, thread/pthread.c, follows the
 * same convention).
 */
#include <pthread.h>

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include <win/win_base.h>

#include "../thread/tcb.h"
#include "internal.h"

#define GS_EAGAIN 11
#define GS_EDEADLK 35

/* The POSIX minimum pthread_attr_setstacksize accepts, same as Linux. */
#define GS_MIN_STACK_SIZE 16384ul
#define GS_FALLBACK_STACK_SIZE (8ul * 1024ul * 1024ul)

/* POSIX bounds the passes of a destructor that re-registers its value;
 * the bound and the destructor runner live in os/windows/sync.c. */

/* Once states: the initializer has not run / has run. The windows once
 * control serializes the initializer on its SRW lock, so no third
 * "running" state exists (the Linux futex scheme needs one). */
#define GS_ONCE_DONE 1

/* Serializes the exit decision with pthread_detach and pthread_join. */
static SRWLOCK gs_exit_lock;

/* The live-thread counter (design S8 4.7, POSIX exit semantics): one
 * increment per created worker, one decrement per worker exit. The
 * last thread out decides how the process ends - when the counter
 * reaches zero, that exit is the process exit and must run the
 * exit(0) semantics (atexit handlers, stdio flush, ExitProcess), not
 * the bare ExitThread, which would skip both. The main thread does
 * not count: it is the process's own start-up thread, so a plain
 * return from main or exit() remains the primary exit path, and a
 * pthread_exit in the main thread with live workers just ends that
 * thread (the last worker then performs the exit(0) semantics). */
static volatile LONG gs_threads_live = 1;

/* The key table: one destructor and one used flag per key index. The
 * flags, not the pointers, tell a free slot from a key that was
 * created without a destructor. pthread_key_* here own it; the
 * destructor runner (os/windows/sync.c) reads it at exit. */
SRWLOCK gs_key_lock;
void (*gs_key_destructors[PTHREAD_KEYS_MAX])(void *);
int gs_key_used[PTHREAD_KEYS_MAX];

/* ---- attributes ---- */

int pthread_attr_init(pthread_attr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    /* The default worker reserve is the main thread's own reserve
     * (__gs_main_stack_size, core/start.c): a worker should be able to
     * recurse as deeply as the program's start-up thread. */
    unsigned long long main_reserve = __gs_main_stack_size();
    attr->stacksize = main_reserve ? (size_t)main_reserve
                                   : GS_FALLBACK_STACK_SIZE;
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

int pthread_attr_getdetachstate(const pthread_attr_t *attr,
                                int *detachstate) {
    if (!attr || !detachstate) {
        return EINVAL;
    }
    *detachstate = attr->detachstate;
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

/* pthread_getattr_np and pthread_attr_getstack have no windows form:
 * the OS owns a worker's stack and GetCurrentThreadStackLimits reads
 * only the calling thread's limits, not an arbitrary pthread_t's. The
 * selftest lines are excluded (check.py POSIX_SYMBOLS_WINDOWS_EXCLUDED). */

/* ---- create / join / detach / self / exit ---- */

static _Noreturn void gs_thread_finalize(void *retval);

static DWORD WINAPI gs_thread_trampoline(void *arg) {
    struct gs_tcb *tcb = arg;

    /* First touch of the emutls-served pointer: from here on, every
     * library call of this thread sees its own record. */
    __gs_tcb_install(tcb);
    void *result = tcb->win_start(tcb->win_arg);
    gs_thread_finalize(result);
    /* gs_thread_finalize never returns: it ends the thread itself,
     * with the exit(0) semantics when this was the last thread. */
    ExitThread(0);
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg) {
    if (!thread || !start_routine) {
        return EINVAL;
    }
    size_t stack_size = attr ? attr->stacksize : 0;
    int detachstate = attr ? attr->detachstate : PTHREAD_CREATE_JOINABLE;
    if (detachstate != PTHREAD_CREATE_JOINABLE &&
        detachstate != PTHREAD_CREATE_DETACHED) {
        return EINVAL;
    }
    if (stack_size && stack_size < GS_MIN_STACK_SIZE) {
        return EINVAL;
    }

    struct gs_tcb *tcb = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                   sizeof(struct gs_tcb));
    if (!tcb) {
        return GS_EAGAIN;
    }
    /* The start routine rides in the record: the trampoline's only
     * argument is the record itself. The stack-bounds words Linux uses
     * stay unused - the OS owns a windows worker stack. */
    tcb->win_start = start_routine;
    tcb->win_arg = arg;
    /* The detached mark must be set before CreateThread: the exit path
     * reads it, and a detached-at-create handle is closed here instead
     * of being stored for a joiner that will never come. The counter
     * increments before the create for the same reason: a worker can
     * run to its exit and decrement before this call gets scheduled
     * again, and a decrement to zero must see the thread it counts. */
    tcb->detached = detachstate == PTHREAD_CREATE_DETACHED;
    __sync_add_and_fetch(&gs_threads_live, 1);
    HANDLE handle = CreateThread(0, stack_size, gs_thread_trampoline,
                                 tcb, STACK_SIZE_PARAM_IS_A_RESERVATION, 0);
    if (!handle) {
        __sync_sub_and_fetch(&gs_threads_live, 1);
        HeapFree(GetProcessHeap(), 0, tcb);
        return GS_EAGAIN;
    }
    /* detachstate, never tcb->detached: a detached worker can free its
     * record before this line runs, and the field would be a read (or
     * worse, a store through tcb->win_handle) of freed memory. */
    if (detachstate == PTHREAD_CREATE_DETACHED) {
        CloseHandle(handle);
    } else {
        tcb->win_handle = handle;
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
    AcquireSRWLockExclusive(&gs_exit_lock);
    if (tcb->detached || tcb->joining) {
        ReleaseSRWLockExclusive(&gs_exit_lock);
        return EINVAL;
    }
    tcb->joining = 1;
    HANDLE handle = (HANDLE)tcb->win_handle;
    ReleaseSRWLockExclusive(&gs_exit_lock);

    int result = 0;
    if (WaitForSingleObject(handle, INFINITE) != WAIT_OBJECT_0) {
        result = EINVAL;
    }
    AcquireSRWLockExclusive(&gs_exit_lock);
    void *value = tcb->result;
    tcb->joining = 0;
    /* The record is spent either way; the mark also turns any later
     * detach into the same EINVAL a second join deserves. */
    tcb->detached = 1;
    ReleaseSRWLockExclusive(&gs_exit_lock);
    /* The handle and the record belong to the (only) joiner on every
     * path: hand them back even when the wait failed, or both would
     * leak - nobody else may touch them after the spent mark above. */
    if (!result && retval) {
        *retval = value;
    }
    CloseHandle(handle);
    HeapFree(GetProcessHeap(), 0, tcb);
    return result;
}

int pthread_detach(pthread_t thread) {
    struct gs_tcb *tcb = thread;

    if (!tcb) {
        return EINVAL;
    }
    AcquireSRWLockExclusive(&gs_exit_lock);
    if (tcb->detached || tcb->joining) {
        ReleaseSRWLockExclusive(&gs_exit_lock);
        return EINVAL;
    }
    tcb->detached = 1;
    if (tcb->exiting) {
        /* The thread finished its exit decision and will never close
         * the handle or free the record: its record survives exactly
         * for this call. */
        HANDLE handle = (HANDLE)tcb->win_handle;
        tcb->win_handle = 0;
        ReleaseSRWLockExclusive(&gs_exit_lock);
        if (handle) {
            CloseHandle(handle);
        }
        HeapFree(GetProcessHeap(), 0, tcb);
        return 0;
    }
    /* A worker that exits later sees the flag and releases its own
     * record; the handle ends now, nobody would wait on it. */
    HANDLE handle = (HANDLE)tcb->win_handle;
    tcb->win_handle = 0;
    ReleaseSRWLockExclusive(&gs_exit_lock);
    if (handle) {
        CloseHandle(handle);
    }
    return 0;
}

pthread_t pthread_self(void) {
    return (pthread_t)__gs_tcb_self();
}

int pthread_equal(pthread_t thread1, pthread_t thread2) {
    return thread1 == thread2;
}

/* The common tail of pthread_exit and the trampoline: store the return
 * value, run the key destructors while the thread can still call
 * pthread_getspecific, then make the exit decision under the exit lock.
 * A detached thread frees its own record; a joinable one leaves it -
 * and the handle - to the joiner or to a later pthread_detach.
 *
 * The allocator hook runs here for interface parity with the Linux
 * layer: on windows it is a no-op, because the per-thread allocator
 * cache is built only on __linux__ (core/malloc.c) - there is no
 * thread cache to flush and nothing to leak on this target. The
 * windows allocator always takes the global heap lock.
 *
 * Exit semantics (POSIX): when the last thread terminates, the process
 * ends as if exit(0) had been called; when the main thread calls
 * pthread_exit with workers alive, only that thread ends (ExitThread)
 * and the workers carry on. The live-thread counter tells the two
 * cases apart: a decrement to zero performs the exit(0) semantics -
 * atexit handlers, stdio flush, ExitProcess (os/windows/syscalls.c). */
static _Noreturn void gs_thread_finalize(void *retval) {
    struct gs_tcb *tcb = (struct gs_tcb *)__gs_tcb_self();

    if (tcb) {
        tcb->result = retval;
    }
    __gs_key_run_destructors(tcb);
    __gs_malloc_thread_cleanup();
    LONG left = __sync_sub_and_fetch(&gs_threads_live, 1);
    int self_release = 0;
    if (tcb) {
        AcquireSRWLockExclusive(&gs_exit_lock);
        tcb->exiting = 1;
        self_release = tcb->detached;
        ReleaseSRWLockExclusive(&gs_exit_lock);
    }
    if (self_release) {
        HeapFree(GetProcessHeap(), 0, tcb);
    }
    if (left == 0) {
        /* Last thread: the process exit must run the exit(0)
         * semantics, POSIX does not leave the atexit handlers and
         * the buffered stdio behind. */
        exit(0);
    }
    ExitThread(0);
}

void pthread_exit(void *retval) {
    gs_thread_finalize(retval);
}

/* ---- mutexes: one SRWLOCK per object ---- */

/* A zeroed SRWLOCK is SRWLOCK_INIT, so PTHREAD_MUTEX_INITIALIZER and a
 * pthread_mutex_init both start from the same state; the init and
 * destroy calls are therefore pure validation. */

int pthread_mutex_init(pthread_mutex_t *mutex, const void *attr) {
    /* Mutex attributes (robust, recursive, error-checking) do not exist
     * in this ABI, so attr can only be NULL. */
    (void)attr;
    if (!mutex) {
        return EINVAL;
    }
    mutex->srw = 0;
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex) {
    if (!mutex) {
        return EINVAL;
    }
    /* Destroying a mutex another thread holds or waits on is a program
     * error; like POSIX, this call does not try to detect it. */
    mutex->srw = 0;
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex) {
    if (!mutex) {
        return EINVAL;
    }
    AcquireSRWLockExclusive((SRWLOCK *)&mutex->srw);
    return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *mutex) {
    if (!mutex) {
        return EINVAL;
    }
    return TryAcquireSRWLockExclusive((SRWLOCK *)&mutex->srw) ? 0 : EBUSY;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex) {
    if (!mutex) {
        return EINVAL;
    }
    ReleaseSRWLockExclusive((SRWLOCK *)&mutex->srw);
    return 0;
}

/* ---- condition variables ---- */

/*
 * The clock question: SleepConditionVariableSRW takes a relative
 * millisecond timeout, so the wait converts the caller's absolute
 * deadline into "deadline minus now" against the cond's own clock -
 * gs_win_deadline_ms handles any clock_gettime clock. The default and
 * the condattr default are CLOCK_REALTIME, as POSIX requires (the
 * portable pthread_cond_init(&c, 0) + clock_gettime(CLOCK_REALTIME)
 * + pthread_cond_timedwait pattern must not expire early, which a
 * monotonic reading of a realtime deadline would do);
 * pthread_condattr_setclock accepts CLOCK_MONOTONIC and CLOCK_REALTIME.
 * The millisecond granularity is the documented deviation from the S7
 * nanosecond futex deadlines (design S8 4.7). A statically initialized
 * cond carries clockid 0; the wait functions read the field only in
 * timedwait and treat 0 like CLOCK_REALTIME, since the field only ever
 * records what the attr protocol put there.
 */

int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr) {
    if (!cond) {
        return EINVAL;
    }
    int clockid = attr ? attr->clockid : CLOCK_REALTIME;
    if (clockid != CLOCK_MONOTONIC && clockid != CLOCK_REALTIME) {
        return EINVAL;
    }
    InitializeConditionVariable((CONDITION_VARIABLE *)&cond->cv);
    cond->clockid = clockid;
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond) {
    if (!cond) {
        return EINVAL;
    }
    /* Destroying a condvar another thread waits on is a program error;
     * the object goes back to the initializer state. */
    cond->cv = 0;
    cond->clockid = 0;
    return 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) {
    if (!cond || !mutex) {
        return EINVAL;
    }
    /* SleepConditionVariableSRW releases the mutex, sleeps and
     * re-acquires it before returning; the caller's predicate check
     * stays the lost-wakeup guard, as with any CV. A FALSE from an
     * INFINITE wait is not a wake: the object is broken, report the
     * error instead of pretending the predicate may have fired. */
    BOOL woke = SleepConditionVariableSRW((CONDITION_VARIABLE *)&cond->cv,
                                          (SRWLOCK *)&mutex->srw, INFINITE,
                                          0);
    return woke ? 0 : EINVAL;
}

/* A relative millisecond count from the clock's now to the absolute
 * deadline: 0 when it has already passed, bounded by INFINITE (the
 * wait calls take a DWORD). The remainder under one millisecond is
 * kept - the nanoseconds round up - so a deadline closer than 1 ms
 * still waits instead of expiring on the spot. Shared with
 * os/windows/sem.c. */
unsigned long gs_win_deadline_ms(int clockid,
                                 const struct timespec *deadline) {
    struct timespec now;
    if (clock_gettime(clockid, &now) != 0) {
        return INFINITE;
    }
    long long ns = (long long)(deadline->tv_sec - now.tv_sec) * 1000000000LL +
                   ((long long)deadline->tv_nsec - now.tv_nsec);
    if (ns <= 0) {
        return 0;
    }
    long long ms = (ns + 999999LL) / 1000000LL;
    return ms >= (long long)INFINITE ? INFINITE : (unsigned long)ms;
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *abstime) {
    if (!cond || !mutex || !abstime) {
        return EINVAL;
    }
    if (abstime->tv_sec < 0 || abstime->tv_nsec < 0 ||
        abstime->tv_nsec >= 1000000000L) {
        return EINVAL;
    }
    /* The deadline is absolute on the cond's own clock; the default
     * cond (and a statically initialized one) measures realtime. */
    unsigned long ms = gs_win_deadline_ms(
        cond->clockid ? cond->clockid : CLOCK_REALTIME, abstime);
    BOOL woke = SleepConditionVariableSRW((CONDITION_VARIABLE *)&cond->cv,
                                          (SRWLOCK *)&mutex->srw, ms, 0);
    /* A zero deadline skips the wait entirely, but the mutex must be
     * ours on return either way: SleepConditionVariableSRW always
     * re-acquires it, even when it reports the timeout. */
    return woke ? 0 : ETIMEDOUT;
}

int pthread_cond_signal(pthread_cond_t *cond) {
    if (!cond) {
        return EINVAL;
    }
    WakeConditionVariable((CONDITION_VARIABLE *)&cond->cv);
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond) {
    if (!cond) {
        return EINVAL;
    }
    WakeAllConditionVariable((CONDITION_VARIABLE *)&cond->cv);
    return 0;
}

int pthread_condattr_init(pthread_condattr_t *attr) {
    if (!attr) {
        return EINVAL;
    }
    /* POSIX default: the realtime clock. */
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
    /* The clocks a windows condition variable can wait on: the wait
     * takes a relative timeout, so both clock_gettime clocks work. */
    if (clockid != CLOCK_MONOTONIC && clockid != CLOCK_REALTIME) {
        return EINVAL;
    }
    attr->clockid = clockid;
    return 0;
}

/* ---- once ---- */

int pthread_once(pthread_once_t *once_control, void (*init_routine)(void)) {
    if (!once_control || !init_routine) {
        return EINVAL;
    }
    /* The winner holds the exclusive lock while the initializer runs;
     * every other caller blocks on the same lock and re-reads the done
     * state after it. A caller after completion takes the lock too -
     * one uncontended SRW acquire, no syscall on the fast path is the
     * price of the tiny windows object. */
    AcquireSRWLockExclusive((SRWLOCK *)&once_control->srw);
    if (once_control->state != GS_ONCE_DONE) {
        init_routine();
        once_control->state = GS_ONCE_DONE;
    }
    ReleaseSRWLockExclusive((SRWLOCK *)&once_control->srw);
    return 0;
}

/* ---- thread-specific data ---- */

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *)) {
    unsigned int i;

    if (!key) {
        return EINVAL;
    }
    AcquireSRWLockExclusive(&gs_key_lock);
    for (i = 0; i < PTHREAD_KEYS_MAX; i++) {
        if (!gs_key_used[i]) {
            gs_key_destructors[i] = destructor;
            gs_key_used[i] = 1;
            ReleaseSRWLockExclusive(&gs_key_lock);
            *key = i;
            return 0;
        }
    }
    ReleaseSRWLockExclusive(&gs_key_lock);
    return GS_EAGAIN;
}

int pthread_key_delete(pthread_key_t key) {
    if (key >= PTHREAD_KEYS_MAX) {
        return EINVAL;
    }
    AcquireSRWLockExclusive(&gs_key_lock);
    if (!gs_key_used[key]) {
        ReleaseSRWLockExclusive(&gs_key_lock);
        return EINVAL;
    }
    /*
     * The key's destructor never runs again. Values other threads
     * already stored stay in their records, which is what other pthread
     * implementations do too: use of a deleted key is undefined, and a
     * later reuse of the index cannot tell an old value from its own.
     */
    gs_key_destructors[key] = 0;
    gs_key_used[key] = 0;
    ReleaseSRWLockExclusive(&gs_key_lock);
    return 0;
}

void *pthread_getspecific(pthread_key_t key) {
    struct gs_tcb *self;

    if (key >= PTHREAD_KEYS_MAX) {
        return 0;
    }
    AcquireSRWLockShared(&gs_key_lock);
    int used = gs_key_used[key];
    ReleaseSRWLockShared(&gs_key_lock);
    if (!used) {
        return 0;
    }
    self = (struct gs_tcb *)__gs_tcb_self();
    return self ? self->keys[key] : 0;
}

int pthread_setspecific(pthread_key_t key, const void *value) {
    struct gs_tcb *self;

    if (key >= PTHREAD_KEYS_MAX) {
        return EINVAL;
    }
    AcquireSRWLockShared(&gs_key_lock);
    int used = gs_key_used[key];
    ReleaseSRWLockShared(&gs_key_lock);
    if (!used) {
        return EINVAL;
    }
    self = (struct gs_tcb *)__gs_tcb_self();
    if (!self) {
        return EINVAL;
    }
    self->keys[key] = (void *)value;
    return 0;
}
