#ifndef GS_SYS_TYPES_H
#define GS_SYS_TYPES_H

#include <stddef.h>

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
