#include <errno.h>
#include <unistd.h>

/* Main-thread TLS: .tdata is copied, .tbss is zeroed, and errno lives in
 * the same block. The failing calls at the end check that the wrappers
 * report the kernel's -errno through errno, and that a successful call
 * leaves errno alone. */

static __thread int a = 42;
static __thread int b;

extern void *__gs_tcb_self(void);

int main(void) {
    if (a != 42 || b != 0) {
        return 1;
    }
    a = 7;
    b = 9;
    if (!__gs_tcb_self()) {
        return 2;
    }
    errno = 3;
    if (*__errno_location() != 3) {
        return 3;
    }
    if (write(-1, "x", 1) != -1 || errno != EBADF) {
        return 4;
    }
    if (syscall(9999, 0, 0, 0, 0, 0, 0) != -1 || errno != ENOSYS) {
        return 5;
    }
    if (write(1, "ok tls\n", 7) != 7 || errno != ENOSYS) {
        return 6;
    }
    return 0;
}
