#ifndef GS_SYS_UIO_H
#define GS_SYS_UIO_H

#include <stddef.h>

/* The scatter/gather element the sendmsg/recvmsg syscalls exchange:
 * kernel-compatible, 16 bytes on 64-bit (verified by Task 1's spike
 * probe against the host glibc layout). */
struct iovec {
    void *iov_base;
    size_t iov_len;
};

#endif
