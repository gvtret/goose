#include "internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

/*
 * POSIX error contract: the kernel returns -errno and the wrapper stores
 * it in errno and returns -1. A successful call leaves errno alone.
 */
static long result(long r) {
    if (r < 0) {
        errno = (int)-r;
        return -1;
    }
    return r;
}

ssize_t write(int fd, const void *buf, size_t count) {
    return (ssize_t)result(__gs_syscall6(SYS_write, fd, (long)buf,
                                         (long)count, 0, 0, 0));
}

void _exit(int code) {
    __gs_syscall6(SYS_exit_group, code, 0, 0, 0, 0, 0);
    for (;;) {
    }
}

void _Exit(int code) {
    _exit(code);
}

static void (*gs_atexit_fns[32])(void);
static int gs_atexit_count;

int atexit(void (*function)(void)) {
    if (!function) {
        return -1;
    }
    if (gs_atexit_count >= 32) {
        /* Overflow: not handled here (ponytail: add dynamic list when needed). */
        return -1;
    }
    gs_atexit_fns[gs_atexit_count++] = function;
    return 0;
}

void exit(int code) {
    /* Run atexit handlers LIFO. */
    while (gs_atexit_count > 0) {
        void (*fn)(void) = gs_atexit_fns[--gs_atexit_count];
        if (fn) {
            fn();
        }
    }
    fflush(0);
    _exit(code);
}

int pause(void) {
#if defined(__aarch64__)
    /* aarch64 has no pause syscall; the kernel idiom, also glibc's,
     * is ppoll with no fds, no timeout and an unmodified signal
     * mask: it waits for any unblocked signal, and the result()
     * wrapper turns -EINTR into the documented -1/EINTR return. */
    return (int)result(__gs_syscall6(SYS_ppoll, 0, 0, 0, 0, 0, 0));
#else
    return (int)result(__gs_syscall6(SYS_pause, 0, 0, 0, 0, 0, 0));
#endif
}

long syscall(long number, ...) {
    va_list ap;
    va_start(ap, number);
    long a1 = va_arg(ap, long);
    long a2 = va_arg(ap, long);
    long a3 = va_arg(ap, long);
    long a4 = va_arg(ap, long);
    long a5 = va_arg(ap, long);
    long a6 = va_arg(ap, long);
    va_end(ap);
    return result(__gs_syscall6(number, a1, a2, a3, a4, a5, a6));
}
