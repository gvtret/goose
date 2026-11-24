#include <errno.h>
#include <unistd.h>

/* Main-thread TLS: .tdata is copied, .tbss is zeroed, and errno lives in
 * the same block. The failing calls at the end check that the wrappers
 * report the kernel's -errno through errno, and that a successful call
 * leaves errno alone. The auxiliary vector check pins the argument order
 * of __gs_start_c: a swap with stack_top would leave __gs_auxv pointing
 * at argc. */

static __thread int a = 42;
static __thread int b;

extern void *__gs_tcb_self(void);
extern unsigned long *__gs_auxv;

/* AT_PAGESZ; the value 4096 is the pinned page size of this target. */
#define AT_PAGESZ 6

int main(void) {
    unsigned long *aux;
    int pagesz = 0;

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
    /* Scan to AT_NULL instead of checking __gs_auxv[0]: on x86-64 Linux
     * AT_SYSINFO_EHDR (33) is commonly the first entry. */
    aux = __gs_auxv;
    if (!aux) {
        return 7;
    }
    while (aux[0] != 0) {
        if (aux[0] == AT_PAGESZ && aux[1] == 4096) {
            pagesz = 1;
        }
        aux += 2;
    }
    if (!pagesz) {
        return 8;
    }
    return 0;
}
