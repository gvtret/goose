/* The semaphore layer of the x86_64-windows target (design S8 4.14).
 *
 * Unnamed: one SRWLOCK plus one condition variable guard a counter in
 * the object itself (sem[0] = lock, sem[1] = cv, sem[2] = value); wait
 * sleeps on the cv, post wakes one waiter. sem_getvalue reads the real
 * counter, which the kernel semaphores cannot answer.
 *
 * Named: CreateSemaphoreW/OpenSemaphoreW over the UTF-16 name
 * ("Local\gs-sem-<name>", a per-session namespace) with the handle in
 * sem[0] and the named tag 1 in sem[1]. sem_getvalue on a named
 * semaphore returns -1/EINVAL - the documented deviation: the kernel
 * object has no counter query. sem_unlink is the second documented
 * deviation: a Windows named object cannot be removed while open, so
 * the call validates the name and reports success; the object
 * disappears when its last handle closes.
 */
#include <semaphore.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include <win/win_base.h>

#include "internal.h"

#define GS_SEM_NAMED 1
/* Name prefix: "Local\" keeps the semaphore inside the caller's logon
 * session, the closest POSIX namespace match for /dev/shm. */
#define GS_SEM_PREFIX L"Local\\gs-sem-"
#define GS_SEM_PREFIX_LEN 13

static int sem_is_named(const sem_t *sem) {
    return sem->sem[1] == (void *)(size_t)GS_SEM_NAMED;
}

/* The unnamed view: the slots alias one SRWLOCK, one condition
 * variable and the value. */
static SRWLOCK *sem_lock(sem_t *sem) {
    return (SRWLOCK *)&sem->sem[0];
}

static CONDITION_VARIABLE *sem_cv(sem_t *sem) {
    return (CONDITION_VARIABLE *)&sem->sem[1];
}

static unsigned int *sem_value(sem_t *sem) {
    return (unsigned int *)&sem->sem[2];
}

int sem_init(sem_t *sem, int pshared, unsigned int value) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (pshared != 0) {
        /* No cross-process unnamed form: a windows unnamed object
         * lives in one address space. */
        errno = EINVAL;
        return -1;
    }
    if (value > (unsigned int)LONG_MAX) {
        /* ReleaseSemaphore counts in LONGs. */
        errno = EINVAL;
        return -1;
    }
    sem->sem[0] = 0;
    sem->sem[1] = 0;
    *sem_value(sem) = value;
    return 0;
}

int sem_destroy(sem_t *sem) {
    if (!sem || sem_is_named(sem)) {
        errno = EINVAL;
        return -1;
    }
    sem->sem[0] = 0;
    sem->sem[1] = 0;
    *sem_value(sem) = 0;
    return 0;
}

/* The caller holds the lock and the counter is positive; consume one
 * permit and release. */
static void sem_consume_locked(sem_t *sem) {
    (*sem_value(sem))--;
    ReleaseSRWLockExclusive(sem_lock(sem));
}

static int sem_wait_unnamed(sem_t *sem) {
    AcquireSRWLockExclusive(sem_lock(sem));
    while (*sem_value(sem) == 0) {
        /* The wake re-acquires the exclusive lock, so the counter is
         * read guarded; a spurious return only loops once more. */
        SleepConditionVariableSRW(sem_cv(sem), sem_lock(sem), INFINITE, 0);
    }
    sem_consume_locked(sem);
    return 0;
}

static int sem_trywait_unnamed(sem_t *sem) {
    AcquireSRWLockExclusive(sem_lock(sem));
    if (*sem_value(sem) == 0) {
        ReleaseSRWLockExclusive(sem_lock(sem));
        errno = EAGAIN;
        return -1;
    }
    sem_consume_locked(sem);
    return 0;
}

static int sem_timedwait_unnamed(sem_t *sem,
                                 const struct timespec *abs_timeout) {
    AcquireSRWLockExclusive(sem_lock(sem));
    while (*sem_value(sem) == 0) {
        unsigned long ms = gs_win_deadline_ms(CLOCK_REALTIME, abs_timeout);
        BOOL woke = SleepConditionVariableSRW(sem_cv(sem), sem_lock(sem),
                                              ms, 0);
        if (!woke) {
            ReleaseSRWLockExclusive(sem_lock(sem));
            errno = ETIMEDOUT;
            return -1;
        }
    }
    sem_consume_locked(sem);
    return 0;
}

int sem_wait(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        HANDLE handle = (HANDLE)sem->sem[0];
        /* No cancellation points and no signals on this target: the
         * wait returns when a post releases the object. */
        if (WaitForSingleObject(handle, INFINITE) != WAIT_OBJECT_0) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    }
    return sem_wait_unnamed(sem);
}

int sem_trywait(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        HANDLE handle = (HANDLE)sem->sem[0];
        DWORD r = WaitForSingleObject(handle, 0);
        if (r == WAIT_OBJECT_0) {
            return 0;
        }
        errno = EAGAIN;
        return -1;
    }
    return sem_trywait_unnamed(sem);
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
        HANDLE handle = (HANDLE)sem->sem[0];
        DWORD ms = (DWORD)gs_win_deadline_ms(CLOCK_REALTIME, abs_timeout);
        DWORD r = WaitForSingleObject(handle, ms);
        if (r == WAIT_OBJECT_0) {
            return 0;
        }
        errno = r == WAIT_TIMEOUT ? ETIMEDOUT : EINVAL;
        return -1;
    }
    return sem_timedwait_unnamed(sem, abs_timeout);
}

int sem_post(sem_t *sem) {
    if (!sem) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        if (!ReleaseSemaphore((HANDLE)sem->sem[0], 1, 0)) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    }
    AcquireSRWLockExclusive(sem_lock(sem));
    (*sem_value(sem))++;
    WakeConditionVariable(sem_cv(sem));
    ReleaseSRWLockExclusive(sem_lock(sem));
    return 0;
}

int sem_getvalue(sem_t *sem, int *sval) {
    if (!sem || !sval) {
        errno = EINVAL;
        return -1;
    }
    if (sem_is_named(sem)) {
        /* Documented deviation (design S8 4.14): a kernel semaphore
         * has no counter query. */
        errno = EINVAL;
        return -1;
    }
    AcquireSRWLockExclusive(sem_lock(sem));
    *sval = (int)*sem_value(sem);
    ReleaseSRWLockExclusive(sem_lock(sem));
    return 0;
}

/* Builds "Local\gs-sem-<name>" from the POSIX name (the leading slash
 * is conventional and dropped). Returns the wide length, or 0 when the
 * name does not fit the buffer. */
static int sem_wname(const char *name, WCHAR *wname, int wchars) {
    int body = 0;
    if (name[0] == '/') {
        name++;
    }
    while (name[body]) {
        body++;
    }
    if (body <= 0) {
        return 0;
    }
    int written = MultiByteToWideChar(CP_UTF8, 0, name, body,
                                      wname + GS_SEM_PREFIX_LEN,
                                      wchars - GS_SEM_PREFIX_LEN);
    if (written <= 0) {
        return 0;
    }
    for (int i = 0; i < GS_SEM_PREFIX_LEN; i++) {
        wname[i] = (WCHAR)GS_SEM_PREFIX[i];
    }
    return GS_SEM_PREFIX_LEN + written;
}

sem_t *sem_open(const char *name, int oflag, ...) {
    mode_t mode = 0644;
    unsigned int value = 0;

    if (!name || name[0] != '/') {
        errno = EINVAL;
        return SEM_FAILED;
    }
    if (oflag & O_CREAT) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        value = (unsigned int)va_arg(ap, unsigned int);
        va_end(ap);
        if (value > (unsigned int)LONG_MAX) {
            errno = EINVAL;
            return SEM_FAILED;
        }
        (void)mode; /* no POSIX mode bits on a windows object */
    }

    WCHAR wname[128];
    int len = sem_wname(name, wname, 128);
    if (!len) {
        errno = EINVAL;
        return SEM_FAILED;
    }

    /* Create-or-open in one call; GetLastError tells which happened,
     * which is what O_CREAT (value applies only when created) and the
     * plain open (must not have created anything) need to know. */
    HANDLE handle = CreateSemaphoreW(0, (LONG)value, LONG_MAX, wname);
    if (!handle) {
        errno = ENOENT;
        return SEM_FAILED;
    }
    DWORD last = GetLastError();
    if (!(oflag & O_CREAT) && last != ERROR_ALREADY_EXISTS) {
        /* A plain open must have found an existing object. */
        CloseHandle(handle);
        errno = ENOENT;
        return SEM_FAILED;
    }
    if ((oflag & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL) &&
        last == ERROR_ALREADY_EXISTS) {
        CloseHandle(handle);
        errno = EEXIST;
        return SEM_FAILED;
    }

    sem_t *sem = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                           sizeof(sem_t));
    if (!sem) {
        CloseHandle(handle);
        errno = ENOMEM;
        return SEM_FAILED;
    }
    sem->sem[0] = (void *)handle;
    sem->sem[1] = (void *)(size_t)GS_SEM_NAMED;
    return sem;
}

int sem_close(sem_t *sem) {
    if (!sem || !sem_is_named(sem)) {
        errno = EINVAL;
        return -1;
    }
    CloseHandle((HANDLE)sem->sem[0]);
    HeapFree(GetProcessHeap(), 0, sem);
    return 0;
}

int sem_unlink(const char *name) {
    if (!name || name[0] != '/') {
        errno = EINVAL;
        return -1;
    }
    WCHAR wname[128];
    if (!sem_wname(name, wname, 128)) {
        errno = EINVAL;
        return -1;
    }
    /* Documented deviation (design S8 4.14): the named object cannot
     * be removed while handles exist and has no delete-by-name API;
     * it ceases to exist when its last handle closes. */
    return 0;
}
