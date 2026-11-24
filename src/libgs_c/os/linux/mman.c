#include <sys/mman.h>
#include <sys/syscall.h>

#include <errno.h>
#include <stddef.h>

#include "internal.h"

/* Every wrapper returns -1 (MAP_FAILED for mmap) and records the kernel's
 * -errno; success does not touch errno. */
static long failed(long result) {
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return result;
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           long offset) {
    long result = __gs_syscall6(SYS_mmap, (long)addr, (long)length, prot,
                                flags, fd, offset);
    if (result < 0) {
        errno = (int)-result;
        return MAP_FAILED;
    }
    return (void *)result;
}

int munmap(void *addr, size_t length) {
    return (int)failed(__gs_syscall6(SYS_munmap, (long)addr, (long)length,
                                     0, 0, 0, 0));
}

int mprotect(void *addr, size_t length, int prot) {
    return (int)failed(__gs_syscall6(SYS_mprotect, (long)addr, (long)length,
                                     prot, 0, 0, 0));
}

int madvise(void *addr, size_t length, int advice) {
    return (int)failed(__gs_syscall6(SYS_madvise, (long)addr, (long)length,
                                     advice, 0, 0, 0));
}

void *gs_os_alloc(size_t size) {
    void *ptr = mmap(0, size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return ptr == MAP_FAILED ? 0 : ptr;
}

void gs_os_free(void *ptr, size_t size) {
    if (ptr) {
        munmap(ptr, size);
    }
}
