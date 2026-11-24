#include <stdarg.h>

#include <stdlib.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

extern long __gs_syscall6(long number, long a1, long a2, long a3,
                          long a4, long a5, long a6);

/*
 * POSIX error contract: the kernel returns -errno and the wrapper returns
 * -1. Assigning errno = -r happens when the errno module lands (task 3);
 * the shape of the result does not change.
 */
static ssize_t result(long r) {
    return r < 0 ? -1 : (ssize_t)r;
}

ssize_t write(int fd, const void *buf, size_t count) {
    return result(__gs_syscall6(SYS_write, fd, (long)buf, (long)count,
                                0, 0, 0));
}

void _exit(int code) {
    __gs_syscall6(SYS_exit_group, code, 0, 0, 0, 0, 0);
    for (;;) {
    }
}

void _Exit(int code) {
    _exit(code);
}

/* No stream flushing yet: stdio arrives in task 6. */
void exit(int code) {
    _exit(code);
}

void pause(void) {
    (void)__gs_syscall6(SYS_pause, 0, 0, 0, 0, 0, 0);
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
    return __gs_syscall6(number, a1, a2, a3, a4, a5, a6);
}
