#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

#include <errno.h>
#include <stdarg.h>

#include "internal.h"

/* Every wrapper returns -1 and records the kernel's -errno. */
static long checked(long result) {
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return result;
}

int openat(int dirfd, const char *path, int flags, ...) {
    unsigned int mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, unsigned int);
        va_end(args);
    }
    return (int)checked(__gs_syscall6(SYS_openat, dirfd, (long)path, flags,
                                      (long)mode, 0, 0));
}

int open(const char *path, int flags, ...) {
    unsigned int mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, unsigned int);
        va_end(args);
    }
    return (int)checked(__gs_syscall6(SYS_openat, AT_FDCWD, (long)path, flags,
                                      (long)mode, 0, 0));
}

int fcntl(int fd, int command, ...) {
    long argument = 0;
    /* F_SETFD takes an int like F_DUPFD and F_SETFL; without reading it
     * the close-on-exec flag would never be set. */
    if (command == F_DUPFD || command == F_SETFD || command == F_SETFL) {
        va_list args;
        va_start(args, command);
        argument = va_arg(args, int);
        va_end(args);
    }
    return (int)checked(__gs_syscall6(SYS_fcntl, fd, command, argument,
                                      0, 0, 0));
}

int stat(const char *path, struct stat *buf) {
    return (int)checked(__gs_syscall6(SYS_newfstatat, AT_FDCWD, (long)path,
                                      (long)buf, 0, 0, 0));
}

int lstat(const char *path, struct stat *buf) {
    return (int)checked(__gs_syscall6(SYS_newfstatat, AT_FDCWD, (long)path,
                                      (long)buf, AT_SYMLINK_NOFOLLOW, 0, 0));
}

int fstat(int fd, struct stat *buf) {
    return (int)checked(__gs_syscall6(SYS_newfstatat, fd, (long)"", (long)buf,
                                      AT_EMPTY_PATH, 0, 0));
}

int mkdir(const char *path, mode_t mode) {
    return (int)checked(__gs_syscall6(SYS_mkdirat, AT_FDCWD, (long)path,
                                      (long)mode, 0, 0, 0));
}

int unlink(const char *path) {
    return (int)checked(__gs_syscall6(SYS_unlinkat, AT_FDCWD, (long)path,
                                      0, 0, 0, 0));
}

int rmdir(const char *path) {
    return (int)checked(__gs_syscall6(SYS_unlinkat, AT_FDCWD, (long)path,
                                      AT_REMOVEDIR, 0, 0, 0));
}

int rename(const char *from, const char *to) {
    return (int)checked(__gs_syscall6(SYS_renameat, AT_FDCWD, (long)from,
                                      AT_FDCWD, (long)to, 0, 0));
}

ssize_t readlink(const char *path, char *buf, size_t size) {
    return (ssize_t)checked(__gs_syscall6(SYS_readlinkat, AT_FDCWD,
                                          (long)path, (long)buf, (long)size,
                                          0, 0));
}

int fchmod(int fd, mode_t mode) {
    return (int)checked(__gs_syscall6(SYS_fchmod, fd, (long)mode,
                                      0, 0, 0, 0));
}

int fsync(int fd) {
    return (int)checked(__gs_syscall6(SYS_fsync, fd, 0, 0, 0, 0, 0));
}

ssize_t read(int fd, void *buf, size_t count) {
    return (ssize_t)checked(__gs_syscall6(SYS_read, fd, (long)buf,
                                          (long)count, 0, 0, 0));
}

int close(int fd) {
    return (int)checked(__gs_syscall6(SYS_close, fd, 0, 0, 0, 0, 0));
}

off_t lseek(int fd, off_t offset, int whence) {
    return (off_t)checked(__gs_syscall6(SYS_lseek, fd, (long)offset, whence,
                                        0, 0, 0));
}
