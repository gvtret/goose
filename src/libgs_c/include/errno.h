#ifndef GS_ERRNO_H
#define GS_ERRNO_H

/*
 * POSIX errno: a macro, so that errno = 3 and *__errno_location() = 3
 * read and write the same per-thread slot. The variable itself carries a
 * library-private name instead of a plain thread-local "errno".
 */
extern __thread int __gs_errno;
int *__errno_location(void);
#define errno (*__errno_location())

/* The errors the library and the runtime handle; add new values here. */
#define ENOENT 2
#define EINTR 4
#define EIO 5
#define EBADF 9
#define EACCES 13
#define EAGAIN 11
#define EBUSY 16
#define EINVAL 22
#define EEXIST 17
#define ENOMEM 12
#define ECHILD 10
#define ENOSYS 38
#define ENOSPC 28
#define EAFNOSUPPORT 97
#define EADDRNOTAVAIL 99
#define ENETUNREACH 101
#define ETIMEDOUT 110
#define ENOTTY 25

#endif
