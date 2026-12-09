#ifndef GS_PTHREAD_H
#define GS_PTHREAD_H

#include <stddef.h>
#include <time.h>

struct gs_tcb;

typedef struct gs_tcb *pthread_t;

typedef struct {
    size_t stacksize;
    int detachstate;
    void *stackaddr;
} pthread_attr_t;

#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1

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
int pthread_getattr_np(pthread_t thread, pthread_attr_t *attr);
int pthread_attr_getstack(const pthread_attr_t *attr, void **stackaddr,
                          size_t *stacksize);

/*
 * The layouts differ by target: Linux keeps a futex word per object
 * (thread/sync.c), windows stores one SRWLOCK pointer per mutex /
 * rwlock and a lock + condition-variable pointer pair per cond
 * (os/windows/{pthread,sync}.c). A zeroed object is the statically
 * initialized state on both targets.
 */
#if defined(_WIN32)
typedef struct {
    void *srw;
} pthread_mutex_t;

#define PTHREAD_MUTEX_INITIALIZER { 0 }

typedef struct {
    void *srw;
    void *cv;
    int clockid;
} pthread_cond_t;

#define PTHREAD_COND_INITIALIZER { 0, 0, 0 }
#else
typedef struct {
    int word;
} pthread_mutex_t;

#define PTHREAD_MUTEX_INITIALIZER { 0 }

typedef struct {
    unsigned int seq;
    unsigned int waiters;
    int clockid;
} pthread_cond_t;

#define PTHREAD_COND_INITIALIZER { 0, 0, 0 }
#endif

typedef struct {
    int clockid;
} pthread_condattr_t;

typedef unsigned int pthread_key_t;

#if defined(_WIN32)
/* The windows once control is a lock plus the state word: the futex
 * word scheme of the Linux target does not exist there. */
typedef struct {
    void *srw;
    int state;
} pthread_once_t;

#define PTHREAD_ONCE_INIT { 0, 0 }
#else
typedef int pthread_once_t;

#define PTHREAD_ONCE_INIT 0
#endif

#define PTHREAD_KEYS_MAX 128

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

int pthread_once(pthread_once_t *once_control, void (*init_routine)(void));

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *));
int pthread_key_delete(pthread_key_t key);
void *pthread_getspecific(pthread_key_t key);
int pthread_setspecific(pthread_key_t key, const void *value);

size_t __gs_deferred_count(void);
size_t __gs_deferred_total(void);
void __gs_deferred_drain(void);

/* Reader-writer lock: Linux keeps the two futex words of
 * thread/sync.c, windows one SRWLOCK pointer plus the mode the unlock
 * releases (an SRW object remembers neither; the counters are touched
 * only by the current holders, so no extra lock is needed). */
#if defined(_WIN32)
typedef struct {
    void *srw;
    unsigned int readers;
    int writer;
} pthread_rwlock_t;
#else
typedef struct {
    int word[2];
} pthread_rwlock_t;
#endif

#define PTHREAD_RWLOCK_INITIALIZER { 0 }

typedef struct {
    int pshared;
} pthread_rwlockattr_t;

#define PTHREAD_RWLOCKATTR_INITIALIZER { 0 }

/* Barrier: Linux keeps the countdown words of thread/sync.c; windows
 * keeps them plus one lock and one condition-variable pointer. */
#if defined(_WIN32)
typedef struct {
    unsigned int magic;
    unsigned int count;
    unsigned int generation;
    void *srw;
    void *cv;
} pthread_barrier_t;
#else
typedef struct {
    unsigned int magic;
    unsigned int count;
    unsigned int generation;
    unsigned int spare;
} pthread_barrier_t;
#endif

typedef struct {
    int pshared;
} pthread_barrierattr_t;

#define PTHREAD_BARRIER_SERIAL_THREAD 1

int pthread_rwlock_init(pthread_rwlock_t *rwlock, const pthread_rwlockattr_t *attr);
int pthread_rwlock_destroy(pthread_rwlock_t *rwlock);
int pthread_rwlock_rdlock(pthread_rwlock_t *rwlock);
int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock);
int pthread_rwlock_tryrdlock(pthread_rwlock_t *rwlock);
int pthread_rwlock_trywrlock(pthread_rwlock_t *rwlock);
int pthread_rwlock_unlock(pthread_rwlock_t *rwlock);
int pthread_rwlockattr_init(pthread_rwlockattr_t *attr);
int pthread_rwlockattr_destroy(pthread_rwlockattr_t *attr);

int pthread_barrier_init(pthread_barrier_t *barrier,
                         const pthread_barrierattr_t *attr, unsigned int count);
int pthread_barrier_destroy(pthread_barrier_t *barrier);
int pthread_barrier_wait(pthread_barrier_t *barrier);

#endif