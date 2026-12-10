#ifndef GS_ERRNO_H
#define GS_ERRNO_H

/* The mingw sysroot's stddef.h declares the CRT errno (*_errno()) when
 * _CRT_ERRNO_DEFINED is unset, silently redefining ours to a dllimport
 * the freestanding link cannot resolve. Defining the guard first makes
 * that block a no-op: our macro below stays the only errno. */
#define _CRT_ERRNO_DEFINED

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
#define EMFILE 24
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
#define ESHUTDOWN 108
#define EPROTOTYPE 91
#define EPROTONOSUPPORT 93
#define EOVERFLOW 75
#define ENOTSOCK 88
#define ENOTCONN 107
#define ENOPROTOOPT 92
#define ENOBUFS 105
#define ENETRESET 102
#define ENETDOWN 100
#define EISCONN 106
#define EINPROGRESS 115
#define EHOSTUNREACH 113
#define EFAULT 14
#define EDESTADDRREQ 89
#define ECONNRESET 104
#define ECONNREFUSED 111
#define ECONNABORTED 103
#define EALREADY 114
#define EADDRINUSE 98
#define ETIMEDOUT 110
#define ENOTTY 25

#endif
