#ifndef GS_PTHREAD_H
#define GS_PTHREAD_H

#include <stddef.h>
#include <time.h>

/*
 * A minimal pthread ABI for the freestanding library: pthread_t is the
 * pointer to the thread's control block, and the attributes carry the
 * requested stack size and the detach state, which
 * pthread_attr_getdetachstate hands back; once pthread_getattr_np has
 * filled them, they also carry the address and the size of a running
 * thread's stack. There is no binary compatibility with another libc:
 * the object layouts below are libgs_c's own, and a statically
 * initialized object is all zeros.
 */

struct gs_tcb;

typedef struct gs_tcb *pthread_t;

typedef struct {
    size_t stacksize;
    int detachstate;
    /* The lowest address of a live stack, 0 when none is described. */
    void *stackaddr;
} pthread_attr_t;

#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1

/* pthread_create and friends report errors as positive return values,
 * as POSIX requires; errno is not their error channel. */
int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg);
int pthread_join(pthread_t thread, void **retval);
int pthread_detach(pthread_t thread);
pthread_t pthread_self(void);
int pthread_equal(pthread_t thread1, pthread_t thread2);
void pthread_exit(void *retval) __attribute__((__noreturn__));

int pthread_attr_init(pthread_attr_t *attr);
int pthread_attr_destroy(pthread_attr_t *attr);
int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate);
int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *detachstate);
int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stacksize);
int pthread_attr_getstacksize(const pthread_attr_t *attr, size_t *stacksize);

/*
 * The bounds of the stack a running thread already uses:
 * pthread_getattr_np copies them, with the thread's detach state, from
 * its control block, and pthread_attr_getstack hands the address and
 * the size back. pthread_create still takes only the requested
 * stacksize; stackaddr there is ignored.
 */
int pthread_getattr_np(pthread_t thread, pthread_attr_t *attr);
int pthread_attr_getstack(const pthread_attr_t *attr, void **stackaddr,
                          size_t *stacksize);

/*
 * A mutex is one futex word with three states: 0 is unlocked, 1 is
 * locked with no advertised waiter, and 2 is locked while a waiter may
 * sleep on it. The third state is what lets unlock know whether a wake
 * syscall is needed without one on every unlock.
 */
typedef struct {
    int word;
} pthread_mutex_t;

#define PTHREAD_MUTEX_INITIALIZER { 0 }

/*
 * A condition variable sleeps on its sequence counter, which a signal
 * or a broadcast advances; waiters counts the threads inside a wait so
 * that a signal can skip the wake syscall when nobody can be asleep.
 * clockid is the time base of pthread_cond_timedwait's absolute
 * deadline: CLOCK_REALTIME unless pthread_condattr_setclock changed it.
 */
typedef struct {
    unsigned int seq;
    unsigned int waiters;
    int clockid;
} pthread_cond_t;

#define PTHREAD_COND_INITIALIZER { 0, 0, 0 }

typedef struct {
    int clockid;
} pthread_condattr_t;

/*
 * Thread-specific data: a key is an index into the destructor table and
 * into each thread's slot array of PTHREAD_KEYS_MAX entries. In
 * parallel, pthread_once_t is an atomic state word whose idle value is
 * PTHREAD_ONCE_INIT.
 */
typedef unsigned int pthread_key_t;
typedef int pthread_once_t;

#define PTHREAD_ONCE_INIT 0

/* The number of thread-specific data keys a program may create. */
#define PTHREAD_KEYS_MAX 128

/*
 * Mutex attributes are not supported; the pointer must be NULL. Errors
 * are positive return values, as POSIX requires, and ETIMEDOUT is the
 * pthread_cond_timedwait timeout (errno is not the error channel).
 */
int pthread_mutex_init(pthread_mutex_t *mutex, const void *attr);
int pthread_mutex_destroy(pthread_mutex_t *mutex);
int pthread_mutex_lock(pthread_mutex_t *mutex);
int pthread_mutex_trylock(pthread_mutex_t *mutex);
int pthread_mutex_unlock(pthread_mutex_t *mutex);

int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr);
int pthread_cond_destroy(pthread_cond_t *cond);
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex,
                           const struct timespec *abstime);
int pthread_cond_signal(pthread_cond_t *cond);
int pthread_cond_broadcast(pthread_cond_t *cond);
int pthread_condattr_init(pthread_condattr_t *attr);
int pthread_condattr_destroy(pthread_condattr_t *attr);
int pthread_condattr_setclock(pthread_condattr_t *attr, int clockid);

/* Runs init_routine exactly once, with all other callers waiting for it. */
int pthread_once(pthread_once_t *once_control, void (*init_routine)(void));

/*
 * The destructor of a key runs on the thread that set a value when it
 * leaves through pthread_exit; a destructor may set the key again.
 */
int pthread_key_create(pthread_key_t *key, void (*destructor)(void *));
int pthread_key_delete(pthread_key_t key);
void *pthread_getspecific(pthread_key_t key);
int pthread_setspecific(pthread_key_t key, const void *value);

/*
 * Detached workers cannot free their own stack, so they queue it for a
 * later pthread_create or pthread_exit or for the runtime's drain call.
 * The total counts every enqueue and therefore does not race with the
 * last worker's exit; count is what still awaits release.
 */
size_t __gs_deferred_count(void);
size_t __gs_deferred_total(void);
void __gs_deferred_drain(void);

#endif
