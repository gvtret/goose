#ifndef GS_SEMAPHORE_H
#define GS_SEMAPHORE_H

#include <sys/types.h>
#include <time.h>

/* Task 2 placeholder: Task 7 finalizes this layout (design 4.6) - the
 * unnamed semaphores keep their futex words inline and the named ones
 * carry a pointer to the MAP_SHARED block, so the object must
 * reference shared memory, never copy it. The opaque 32-byte shape
 * stays meanwhile so nothing depends on the internals yet. */
typedef struct {
    unsigned long sem[4];
} sem_t;

int sem_init(sem_t *sem, int pshared, unsigned int value);
int sem_destroy(sem_t *sem);
int sem_wait(sem_t *sem);
int sem_trywait(sem_t *sem);
int sem_timedwait(sem_t *sem, const struct timespec *abs_timeout);
int sem_post(sem_t *sem);
int sem_getvalue(sem_t *sem, int *sval);
sem_t *sem_open(const char *name, int oflag, ...);
int sem_close(sem_t *sem);
int sem_unlink(const char *name);

#endif
