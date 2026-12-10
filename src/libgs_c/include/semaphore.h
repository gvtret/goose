#ifndef GS_SEMAPHORE_H
#define GS_SEMAPHORE_H

#include <sys/types.h>
#include <time.h>

/*
 * Final layout (Task 7): unnamed semaphores keep the futex words inline
 * (uint32_t value; uint32_t waiters;). Named semaphores carry a pointer
 * to the MAP_SHARED block in sem[0] (word[0]); sem[1] holds the fd.
 * The object must reference shared memory, never copy it.
 *
 * Windows layout (os/windows/sem.c): an unnamed semaphore keeps one
 * SRWLOCK (sem[0]), one condition variable (sem[1]) and the counter
 * word (sem[2]) - the value in the low 32 bits, the named tag in the
 * high 32 bits. A named one keeps the kernel HANDLE in sem[0] and the
 * tag 1 in the high half of sem[2]. The slot splits are deliberate:
 * the kernel owns sem[0] and sem[1], and a wake on an unowned
 * condition variable stores the pending-wakeup encoding (the low bit)
 * into the cv slot itself, so no kernel-written slot can carry the
 * tag; the high half of the counter word is never written by the
 * kernel. Slots are pointer-sized on LLP64, so three fit both roles.
 */
#if defined(_WIN32)
typedef struct {
    void *sem[3];
} sem_t;
#else
typedef struct {
    unsigned long sem[4];
} sem_t;
#endif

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

#define SEM_FAILED ((sem_t *)0)

#endif
