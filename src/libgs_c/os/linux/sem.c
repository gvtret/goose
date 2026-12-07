#include <semaphore.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdarg.h>
#include <sys/syscall.h>
#include <stdio.h>

#include "internal.h"

/*
 * Semaphores: unnamed (futex word inline) and named (/dev/shm MAP_SHARED).
 *
 * Unnamed sem_t: sem[0]=value, sem[1]=waiters, sem[3]=0 (marker).
 * Named sem_t: sem[0]=pointer to MAP_SHARED header, sem[1]=fd, sem[3]=1 (marker).
 *
 * Shared header for named: {refcount, value, waiters}.
 */

#define GS_FUTEX_WAIT 0
#define GS_FUTEX_WAKE 1
#define GS_FUTEX_WAIT_BITSET 9
#define GS_FUTEX_CLOCK_REALTIME 256
#define GS_FUTEX_BITSET_MATCH_ANY 0xffffffff
#define GS_FUTEX_WAKE_ALL 0x7fffffff

struct sem_named_header {
    uint32_t refcount;
    uint32_t value;
    uint32_t waiters;
};

static inline int sem_is_named(const sem_t *sem) {
    return sem->sem[3] == 1;
}

static inline uint32_t *sem_value_unnamed(sem_t *sem) {
    return (uint32_t *)sem->sem;
}
static inline uint32_t *sem_waiters_unnamed(sem_t *sem) {
    return (uint32_t *)sem->sem + 1;
}

static inline struct sem_named_header *sem_named_hdr(sem_t *sem) {
    return (struct sem_named_header *)(uintptr_t)sem->sem[0];
}

/* Unnamed */

int sem_init(sem_t *sem, int pshared, unsigned int value) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (pshared != 0) {
        errno = EINVAL;
        return -1;
    }
    sem->sem[0] = (unsigned long)value;
    sem->sem[1] = 0;
    sem->sem[2] = 0;
    sem->sem[3] = 0; /* unnamed marker */
    return 0;
}

int sem_destroy(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        errno = EINVAL;
        return -1;
    }
    sem->sem[0] = 0;
    sem->sem[1] = 0;
    sem->sem[2] = 0;
    sem->sem[3] = 0;
    return 0;
}

static int sem_wait_unnamed(sem_t *sem) {
    uint32_t *value = sem_value_unnamed(sem);
    uint32_t *waiters = sem_waiters_unnamed(sem);

    for (;;) {
        uint32_t v = __atomic_load_n(value, __ATOMIC_ACQUIRE);
        if (v > 0) {
            if (__atomic_compare_exchange_n(value, &v, v - 1, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                return 0;
            }
            continue;
        }
        __atomic_add_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        long r = __gs_syscall6(SYS_futex, (long)(void *)value, GS_FUTEX_WAIT,
                               0, 0, 0, 0);
        __atomic_sub_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        if (r == -EINTR) {
            errno = EINTR;
            return -1;
        }
        if (r < 0 && r != -EAGAIN) {
            errno = (int)-r;
            return -1;
        }
    }
}

static int sem_wait_named(sem_t *sem) {
    struct sem_named_header *hdr = sem_named_hdr(sem);
    uint32_t *value = &hdr->value;
    uint32_t *waiters = &hdr->waiters;

    for (;;) {
        uint32_t v = __atomic_load_n(value, __ATOMIC_ACQUIRE);
        if (v > 0) {
            if (__atomic_compare_exchange_n(value, &v, v - 1, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                return 0;
            }
            continue;
        }
        __atomic_add_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        long r = __gs_syscall6(SYS_futex, (long)(void *)value, GS_FUTEX_WAIT,
                               0, 0, 0, 0);
        __atomic_sub_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        if (r == -EINTR) {
            errno = EINTR;
            return -1;
        }
        if (r < 0 && r != -EAGAIN) {
            errno = (int)-r;
            return -1;
        }
    }
}

int sem_wait(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        return sem_wait_named(sem);
    }
    return sem_wait_unnamed(sem);
}

static int sem_trywait_unnamed(sem_t *sem) {
    uint32_t *value = sem_value_unnamed(sem);
    uint32_t v = __atomic_load_n(value, __ATOMIC_ACQUIRE);
    if (v == 0) {
        errno = EAGAIN;
        return -1;
    }
    if (__atomic_compare_exchange_n(value, &v, v - 1, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return 0;
    }
    errno = EAGAIN;
    return -1;
}

static int sem_trywait_named(sem_t *sem) {
    struct sem_named_header *hdr = sem_named_hdr(sem);
    uint32_t *value = &hdr->value;
    uint32_t v = __atomic_load_n(value, __ATOMIC_ACQUIRE);
    if (v == 0) {
        errno = EAGAIN;
        return -1;
    }
    if (__atomic_compare_exchange_n(value, &v, v - 1, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return 0;
    }
    errno = EAGAIN;
    return -1;
}

int sem_trywait(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        return sem_trywait_named(sem);
    }
    return sem_trywait_unnamed(sem);
}

static int sem_timedwait_unnamed(sem_t *sem, const struct timespec *abs_timeout) {
    uint32_t *value = sem_value_unnamed(sem);
    uint32_t *waiters = sem_waiters_unnamed(sem);

    for (;;) {
        uint32_t v = __atomic_load_n(value, __ATOMIC_ACQUIRE);
        if (v > 0) {
            if (__atomic_compare_exchange_n(value, &v, v - 1, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                return 0;
            }
            continue;
        }
        __atomic_add_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        long flags = GS_FUTEX_WAIT_BITSET | GS_FUTEX_CLOCK_REALTIME;
        long r = __gs_syscall6(SYS_futex, (long)(void *)value, flags,
                               0, (long)(const void *)abs_timeout, 0,
                               GS_FUTEX_BITSET_MATCH_ANY);
        __atomic_sub_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        if (r == -ETIMEDOUT) {
            errno = ETIMEDOUT;
            return -1;
        }
        if (r == -EINTR) {
            uint32_t v2 = __atomic_load_n(value, __ATOMIC_ACQUIRE);
            if (v2 > 0) {
                if (__atomic_compare_exchange_n(value, &v2, v2 - 1, 0,
                                                __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                    return 0;
                }
            }
            errno = EINTR;
            return -1;
        }
        if (r < 0 && r != -EAGAIN) {
            errno = (int)-r;
            return -1;
        }
    }
}

static int sem_timedwait_named(sem_t *sem, const struct timespec *abs_timeout) {
    struct sem_named_header *hdr = sem_named_hdr(sem);
    uint32_t *value = &hdr->value;
    uint32_t *waiters = &hdr->waiters;

    for (;;) {
        uint32_t v = __atomic_load_n(value, __ATOMIC_ACQUIRE);
        if (v > 0) {
            if (__atomic_compare_exchange_n(value, &v, v - 1, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                return 0;
            }
            continue;
        }
        __atomic_add_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        long flags = GS_FUTEX_WAIT_BITSET | GS_FUTEX_CLOCK_REALTIME;
        long r = __gs_syscall6(SYS_futex, (long)(void *)value, flags,
                               0, (long)(const void *)abs_timeout, 0,
                               GS_FUTEX_BITSET_MATCH_ANY);
        __atomic_sub_fetch(waiters, 1, __ATOMIC_SEQ_CST);
        if (r == -ETIMEDOUT) {
            errno = ETIMEDOUT;
            return -1;
        }
        if (r == -EINTR) {
            uint32_t v2 = __atomic_load_n(value, __ATOMIC_ACQUIRE);
            if (v2 > 0) {
                if (__atomic_compare_exchange_n(value, &v2, v2 - 1, 0,
                                                __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                    return 0;
                }
            }
            errno = EINTR;
            return -1;
        }
        if (r < 0 && r != -EAGAIN) {
            errno = (int)-r;
            return -1;
        }
    }
}

int sem_timedwait(sem_t *sem, const struct timespec *abs_timeout) {
    if (!sem || !abs_timeout) {
        errno = EINVAL;
        return -1;
    }
    if (abs_timeout->tv_sec < 0 || abs_timeout->tv_nsec < 0 ||
        abs_timeout->tv_nsec >= 1000000000L) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        return sem_timedwait_named(sem, abs_timeout);
    }
    return sem_timedwait_unnamed(sem, abs_timeout);
}

static int sem_post_unnamed(sem_t *sem) {
    uint32_t *value = sem_value_unnamed(sem);
    uint32_t *waiters = sem_waiters_unnamed(sem);

    __atomic_add_fetch(value, 1, __ATOMIC_RELEASE);
    if (__atomic_load_n(waiters, __ATOMIC_ACQUIRE) != 0) {
        __gs_syscall6(SYS_futex, (long)(void *)value, GS_FUTEX_WAKE,
                      1, 0, 0, 0);
    }
    return 0;
}

static int sem_post_named(sem_t *sem) {
    struct sem_named_header *hdr = sem_named_hdr(sem);
    uint32_t *value = &hdr->value;
    uint32_t *waiters = &hdr->waiters;

    __atomic_add_fetch(value, 1, __ATOMIC_RELEASE);
    if (__atomic_load_n(waiters, __ATOMIC_ACQUIRE) != 0) {
        __gs_syscall6(SYS_futex, (long)(void *)value, GS_FUTEX_WAKE,
                      1, 0, 0, 0);
    }
    return 0;
}

int sem_post(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        return sem_post_named(sem);
    }
    return sem_post_unnamed(sem);
}

int sem_getvalue(sem_t *sem, int *sval) {
    if (!sem || !sval) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        struct sem_named_header *hdr = sem_named_hdr(sem);
        *sval = (int)__atomic_load_n(&hdr->value, __ATOMIC_ACQUIRE);
    } else {
        *sval = (int)__atomic_load_n(sem_value_unnamed(sem), __ATOMIC_ACQUIRE);
    }
    /* Ensure never negative */
    if (*sval < 0) {
        *sval = 0;
    }
    return 0;
}

/* Named */

sem_t *sem_open(const char *name, int oflag, ...) {
    if (!name || name[0] != '/') {
        errno = EINVAL;
        return SEM_FAILED;
    }

    mode_t mode = 0644;
    unsigned int value = 0;

    if (oflag & O_CREAT) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        value = (unsigned int)va_arg(ap, unsigned int);
        va_end(ap);
    }

    char path[256];
    int n = snprintf(path, sizeof path, "/dev/shm/sem.%s", name + 1);
    if (n >= (int)sizeof(path)) {
        errno = ENOMEM;
        return SEM_FAILED;
    }

    int flags = O_RDWR;
    if (oflag & O_CREAT) {
        flags |= O_CREAT;
    }
    if (oflag & O_EXCL) {
        flags |= O_EXCL;
    }

    int fd = open(path, flags, mode);
    if (fd < 0) {
        if (errno == ENOENT || errno == ENOSYS) {
            errno = ENOSYS;
            return SEM_FAILED;
        }
        return SEM_FAILED;
    }

    /* A freshly created file is zero bytes: mmap would map a page the
     * file does not back, and the first store would raise SIGBUS. Grow
     * the file to the header size only when it is empty, so an existing
     * semaphore keeps its contents. */
    if ((oflag & O_CREAT) && lseek(fd, 0, SEEK_END) == 0) {
        if (__gs_syscall6(SYS_ftruncate, fd,
                          (long)sizeof(struct sem_named_header),
                          0, 0, 0, 0) != 0) {
            int err = errno;
            close(fd);
            errno = err;
            return SEM_FAILED;
        }
    }

    void *addr = mmap(NULL, sizeof(struct sem_named_header),
                      PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (addr == MAP_FAILED) {
        int err = errno;
        close(fd);
        errno = err;
        return SEM_FAILED;
    }

    struct sem_named_header *hdr = (struct sem_named_header *)addr;

    if ((oflag & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) {
        /* New semaphore */
        hdr->refcount = 1;
        hdr->value = value;
        hdr->waiters = 0;
    } else if (oflag & O_CREAT) {
        /* May be new or existing; check if we created it */
        /* If the file was just created, initialize; otherwise increment refcount */
        /* Simple approach: if refcount is 0, initialize */
        if (hdr->refcount == 0) {
            hdr->refcount = 1;
            hdr->value = value;
            hdr->waiters = 0;
        } else {
            __atomic_add_fetch(&hdr->refcount, 1, __ATOMIC_ACQ_REL);
        }
    } else {
        /* Opening existing */
        __atomic_add_fetch(&hdr->refcount, 1, __ATOMIC_ACQ_REL);
    }

    sem_t *sem = malloc(sizeof(sem_t));
    if (!sem) {
        munmap(hdr, sizeof(struct sem_named_header));
        close(fd);
        errno = ENOMEM;
        return SEM_FAILED;
    }

    sem->sem[0] = (unsigned long)(uintptr_t)hdr;
    sem->sem[1] = (unsigned long)fd;
    sem->sem[2] = 0;
    sem->sem[3] = 1; /* named marker */

    return sem;
}

int sem_close(sem_t *sem) {
    if (!sem || !sem_is_named(sem)) {
        errno = EINVAL;
        return -1;
    }

    struct sem_named_header *hdr = sem_named_hdr(sem);
    int fd = (int)sem->sem[1];

    __atomic_sub_fetch(&hdr->refcount, 1, __ATOMIC_ACQ_REL);

    munmap(hdr, sizeof(struct sem_named_header));
    close(fd);
    free(sem);
    return 0;
}

int sem_unlink(const char *name) {
    if (!name || name[0] != '/') {
        errno = EINVAL;
        return -1;
    }

    char path[256];
    int n = snprintf(path, sizeof path, "/dev/shm/sem.%s", name + 1);
    if (n >= (int)sizeof(path)) {
        errno = ENOMEM;
        return -1;
    }

    if (unlink(path) < 0) {
        if (errno == ENOENT || errno == ENOSYS || errno == ENOMEM) {
            return 0; /* POSIX: success if not found */
        }
        errno = errno;
        return -1;
    }
    return 0;
}