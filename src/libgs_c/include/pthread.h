#ifndef GS_PTHREAD_H
#define GS_PTHREAD_H

#include <stddef.h>

/*
 * A minimal pthread ABI for the freestanding library: pthread_t is the
 * pointer to the thread's control block, and the attributes carry only
 * a stack size and a detach state. Mutexes, condvars and keys arrive in
 * the synchronization task that extends this header.
 */

struct gs_tcb;

typedef struct gs_tcb *pthread_t;

typedef struct {
    size_t stacksize;
    int detachstate;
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
int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stacksize);
int pthread_attr_getstacksize(const pthread_attr_t *attr, size_t *stacksize);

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
