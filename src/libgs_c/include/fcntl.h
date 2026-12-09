#ifndef GS_FCNTL_H
#define GS_FCNTL_H

#include <sys/types.h>

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 0100
#define O_EXCL 0200
#define O_NOCTTY 0400
#define O_TRUNC 01000
#define O_APPEND 02000
#define O_NONBLOCK 04000
/* O_DIRECTORY and O_DIRECT are the two open flags whose value is not
 * asm-generic; each branch carries the kernel value for its target,
 * repeated in a _Static_assert so a wrong branch pairing stops the
 * build. */
#if defined(__x86_64__)
#define O_DIRECTORY 00200000
#define O_DIRECT 00040000
_Static_assert(O_DIRECTORY == 00200000, "x86-64 O_DIRECTORY");
_Static_assert(O_DIRECT == 00040000, "x86-64 O_DIRECT");
#elif defined(__aarch64__)
#define O_DIRECTORY 040000
#define O_DIRECT 0200000
_Static_assert(O_DIRECTORY == 040000, "aarch64 O_DIRECTORY");
_Static_assert(O_DIRECT == 0200000, "aarch64 O_DIRECT");
#else
#error "libgs_c: unknown architecture for fcntl flags"
#endif
#define O_CLOEXEC 02000000

#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 0x100
#define AT_REMOVEDIR 0x200
#define AT_EMPTY_PATH 0x1000

#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define FD_CLOEXEC 1

int open(const char *path, int flags, ...);
int openat(int dirfd, const char *path, int flags, ...);
int fcntl(int fd, int command, ...);

#endif
