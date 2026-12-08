#ifndef GS_SYS_TYPES_H
#define GS_SYS_TYPES_H

#include <stddef.h>

#if defined(_WIN32)
/* LLP64 (windows): long stays 32 bits, and the <stddef.h> above pulls
 * the C runtime headers, which already declare the 64-bit ssize_t and
 * time_t (corecrt.h) - redeclaring them here would conflict, so they
 * are left to the runtime. The rest of the surface keeps its Linux
 * widths by spelling long as long long: dev/ino/off must hold 64-bit
 * file values there too. */
typedef long long off_t;
typedef long long blksize_t;
typedef long long blkcnt_t;
typedef long long pid_t;
typedef unsigned long long dev_t;
typedef unsigned long long ino_t;
typedef unsigned long long nlink_t;
typedef unsigned int mode_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
#else
/* x86-64 Linux: ssize_t is a 64-bit long. */
typedef long ssize_t;
typedef long off_t;
typedef long blksize_t;
typedef long blkcnt_t;
typedef long pid_t;
typedef unsigned long dev_t;
typedef unsigned long ino_t;
typedef unsigned long nlink_t;
typedef unsigned int mode_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
#endif

#endif
