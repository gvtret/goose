/* stat/fstat and the descriptor control calls of the x86_64-windows
 * target (design S8 3.1): GetFileInformationByHandle fills our struct
 * stat (st_size, S_IFREG/S_IFDIR/S_IFCHR, times via the find-data and
 * by-handle info), fchmod is a no-op that validates the fd, fsync is
 * FlushFileBuffers, fcntl covers F_GETFD/F_SETFD/F_GETFL/F_SETFL on
 * the fd table. openat/readlink have no dirfd or symlink semantics in
 * S8 and fail with ENOSYS (the excluded selftest lines); lstat is stat
 * because no symlinks exist in S8 scope.
 */
#include <win/win_base.h>
#include <win/win_conv.h>

#include "errors.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* The stack buffer one path conversion uses: 1024 UTF-16 units; a
 * longer path fails EINVAL - the errno set has no ENAMETOOLONG
 * (design 4.4 maps unknown names to the codes we have). */
#define GS_WIN_PATH_CHARS 1024

/* FILETIME counts 100ns units from 1601-01-01; Unix from 1970-01-01:
 * the difference is 11644473600 s. */
#define GS_FILETIME_UNIX_EPOCH_DIFF 116444736000000000ull

static void filetime_to_stat(const FILETIME *ft, long long *sec,
                             long long *nsec) {
    unsigned long long units =
        ((unsigned long long)ft->high << 32) | ft->low;
    if (units < GS_FILETIME_UNIX_EPOCH_DIFF) {
        /* Pre-1970 timestamps do not exist on this filesystem layer;
         * clamp instead of wrapping negative. */
        *sec = 0;
        *nsec = 0;
        return;
    }
    units -= GS_FILETIME_UNIX_EPOCH_DIFF;
    *sec = (long long)(units / 10000000ull);
    *nsec = (long long)((units % 10000000ull) * 100ull);
}

/* One struct stat from a handle. Disk handles describe themselves
 * through GetFileInformationByHandle; the non-disk kinds (char device,
 * pipe) are S_IFCHR - the S8 mode set has no S_IFIFO (design 3.5). */
static int stat_handle(HANDLE h, struct stat *buf) {
    DWORD type = GetFileType(h);
    BY_HANDLE_FILE_INFORMATION info;
    memset(buf, 0, sizeof *buf);
    if (type == FILE_TYPE_DISK) {
        if (!GetFileInformationByHandle(h, &info)) {
            errno = gs_win_error_to_errno(GetLastError());
            return -1;
        }
        buf->st_mode =
            (info.attributes & FILE_ATTRIBUTE_DIRECTORY) ? S_IFDIR : S_IFREG;
        buf->st_size = (long long)(((unsigned long long)info.size_high << 32) |
                                   info.size_low);
        buf->st_nlink = info.number_of_links ? info.number_of_links : 1;
        buf->st_ino = ((unsigned long long)info.index_high << 32) |
                      info.index_low;
        filetime_to_stat(&info.last_access, &buf->st_atime_sec,
                         &buf->st_atime_nsec);
        filetime_to_stat(&info.last_write, &buf->st_mtime_sec,
                         &buf->st_mtime_nsec);
        filetime_to_stat(&info.creation, &buf->st_ctime_sec,
                         &buf->st_ctime_nsec);
    } else {
        buf->st_mode = S_IFCHR;
        buf->st_nlink = 1;
    }
    buf->st_blksize = 4096;
    buf->st_blocks = (buf->st_size + 511) / 512;
    return 0;
}

int stat(const char *path, struct stat *buf) {
    WCHAR wbuf[GS_WIN_PATH_CHARS];
    int len = gs_win_utf8_path(path, wbuf, GS_WIN_PATH_CHARS);
    if (len <= 0) {
        errno = (len == 0 && path && !*path) ? ENOENT : EINVAL;
        return -1;
    }
    /* FILE_FLAG_BACKUP_SEMANTICS opens directories too; the access is
     * metadata-only, so even a file we lack write share on works. */
    HANDLE h = CreateFileW(wbuf, FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE |
                               FILE_SHARE_DELETE,
                           0, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, 0);
    if (h == INVALID_HANDLE_VALUE) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    int rc = stat_handle(h, buf);
    CloseHandle(h);
    return rc;
}

int fstat(int fd, struct stat *buf) {
    HANDLE h;
    if (gs_win_fd_get(fd, &h, 0, 0)) {
        errno = EBADF;
        return -1;
    }
    return stat_handle(h, buf);
}

int lstat(const char *path, struct stat *buf) {
    /* No symlink concept in S8 (design 3.1): lstat is stat. */
    return stat(path, buf);
}

int fchmod(int fd, mode_t mode) {
    (void)mode;
    HANDLE h;
    if (gs_win_fd_get(fd, &h, 0, 0)) {
        errno = EBADF;
        return -1;
    }
    /* No-op: Windows ACLs are not POSIX modes (design 3.1). */
    return 0;
}

int fsync(int fd) {
    HANDLE h;
    if (gs_win_fd_get(fd, &h, 0, 0)) {
        errno = EBADF;
        return -1;
    }
    if (GetFileType(h) != FILE_TYPE_DISK) {
        /* FlushFileBuffers on a pipe or console answers
         * ERROR_INVALID_HANDLE; POSIX asks EINVAL for a descriptor
         * whose buffers cannot be flushed (review m4, fix round 1). */
        errno = EINVAL;
        return -1;
    }
    if (!FlushFileBuffers(h)) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return 0;
}

int fcntl(int fd, int command, ...) {
    int value = 0;
    /* F_SETFD and F_SETFL carry an int the caller may have passed;
     * without reading it the flags would never land. */
    if (command == F_SETFD || command == F_SETFL) {
        va_list args;
        va_start(args, command);
        value = va_arg(args, int);
        va_end(args);
    }
    switch (command) {
    case F_GETFD: {
        int fdflags;
        if (gs_win_fd_get_fdflags(fd, &fdflags)) {
            errno = EBADF;
            return -1;
        }
        return fdflags;
    }
    case F_SETFD:
        if (gs_win_fd_set_fdflags(fd, value)) {
            errno = EBADF;
            return -1;
        }
        return 0;
    case F_GETFL: {
        HANDLE h;
        int flags;
        if (gs_win_fd_get(fd, &h, 0, &flags)) {
            errno = EBADF;
            return -1;
        }
        return flags;
    }
    case F_SETFL:
        /* Honest refusal (review m3, fix round 1): the status word is
         * consumed at open - O_APPEND moves the position to the end
         * once, O_* map to the CreateFileW arguments - so a post-open
         * flag change would silently not take effect. POSIX allows
         * EINVAL for an unsupported F_SETFL; F_GETFL still reports the
         * open-time word. */
        (void)value;
        errno = EINVAL;
        return -1;
    default:
        errno = EINVAL;
        return -1;
    }
}

int openat(int dirfd, const char *path, int flags, ...) {
    (void)dirfd;
    (void)path;
    (void)flags;
    /* No dirfd semantics in S8 (design 3.1); the selftest line is
     * excluded on the windows target. */
    errno = ENOSYS;
    return -1;
}

ssize_t readlink(const char *path, char *buf, size_t size) {
    (void)path;
    (void)buf;
    (void)size;
    /* No symlinks in S8 (design 3.1). */
    errno = ENOSYS;
    return -1;
}
