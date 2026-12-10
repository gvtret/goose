/* The file and descriptor plumbing of the x86_64-windows target
 * (design S8 3.1): open through CreateFileW with the O_* flags mapped
 * to access/disposition pairs, read/write/lseek through the handle the
 * fd table (os/windows/fd.c) resolves, pipe via CreatePipe and dup2 via
 * DuplicateHandle. Paths cross the UTF-16 boundary through
 * os/windows/conv.c - the public encoding stays UTF-8 (design S8 4.5).
 * The std fds themselves come from gs_win_fd_init_std at start-up
 * (core/start.c).
 */

/* The mode argument of O_CREAT is a no-op: Windows ACLs are not POSIX
 * modes (the same no-op fchmod documents, design S8 3.1). */

#include <win/win_base.h>
#include <win/win_conv.h>
#include <win/win_sock.h>

#include "errors.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

/* The stack buffer one path conversion uses: 512 UTF-8 bytes stay
 * within 1024 UTF-16 units even when every character is non-BMP (four
 * UTF-8 bytes become one surrogate pair). Longer paths fail EINVAL -
 * the errno set has no ENAMETOOLONG (design 4.4 maps unknown names to
 * the codes we have). */
#define GS_WIN_PATH_CHARS 1024

/* A C-string path to UTF-16 on the given buffer: 0 on failure with
 * errno set (ENOENT for the empty string like POSIX open(""), EINVAL
 * for invalid UTF-8). Returns the units written including the NUL. */
static int path_utf16(const char *path, WCHAR *dst, int dst_chars) {
    int len = gs_win_utf8_path(path, dst, dst_chars);
    if (len <= 0) {
        errno = (len == 0 && path && !*path) ? ENOENT : EINVAL;
        return -1;
    }
    return len;
}

int open(const char *path, int flags, ...) {
    WCHAR wbuf[GS_WIN_PATH_CHARS];
    if (path_utf16(path, wbuf, GS_WIN_PATH_CHARS) < 0) {
        return -1;
    }

    DWORD access;
    switch (flags & 3) {
    case O_RDONLY:
        access = GENERIC_READ;
        break;
    case O_WRONLY:
        access = GENERIC_WRITE;
        break;
    case O_RDWR:
        access = GENERIC_READ | GENERIC_WRITE;
        break;
    default:
        errno = EINVAL;
        return -1;
    }

    int created = flags & O_CREAT;
    int truncated = flags & O_TRUNC;
    int excl = flags & O_EXCL;
    DWORD disposition;
    if (created && truncated) {
        disposition = excl ? CREATE_NEW : CREATE_ALWAYS;
    } else if (created) {
        disposition = excl ? CREATE_NEW : OPEN_ALWAYS;
    } else if (truncated) {
        disposition = TRUNCATE_EXISTING;
    } else {
        disposition = OPEN_EXISTING;
    }

    /* Full sharing: the stdio layer reads a file it still has open for
     * writing (the setvbuf probes open the same path twice). A
     * directory fails here with EACCES: opening one needs
     * FILE_FLAG_BACKUP_SEMANTICS, which open does not pass - S8 reads
     * directory contents only through opendir (review m5). */
    HANDLE h = CreateFileW(wbuf, access,
                           FILE_SHARE_READ | FILE_SHARE_WRITE |
                               FILE_SHARE_DELETE,
                           0, disposition, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }

    int fd = gs_win_fd_alloc(h, GS_WIN_FD_FILE, flags);
    if (fd < 0) {
        CloseHandle(h);
        errno = ENOMEM;
        return -1;
    }
    if (flags & O_APPEND) {
        /* FILE_APPEND_DATA as an access bit would force every WriteFile
         * to append even after an explicit seek; moving the position to
         * the end keeps sequential writes appending while fseek/lseek
         * stay in charge. The POSIX always-append rule against
         * concurrent writers is out of S8 scope. */
        LONG high = 0;
        DWORD res = SetFilePointer(h, 0, &high, FILE_END);
        if (res == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) {
            int saved = gs_win_error_to_errno(GetLastError());
            gs_win_fd_close(fd);
            CloseHandle(h);
            errno = saved;
            return -1;
        }
    }
    return fd;
}

ssize_t read(int fd, void *buf, size_t count) {
    HANDLE h;
    int kind, flags;
    if (gs_win_fd_get(fd, &h, &kind, &flags)) {
        errno = EBADF;
        return -1;
    }
    if (count == 0) {
        return 0;
    }
    /* size_t is 64-bit on LLP64 while ReadFile takes a 32-bit DWORD:
     * clamp, the callers loop anyway. */
    DWORD chunk = count > 0x40000000u ? 0x40000000u : (DWORD)count;
    DWORD done = 0;
    if (!ReadFile(h, buf, chunk, &done, 0)) {
        DWORD err = GetLastError();
        /* The reader of a pipe whose writer is closed has hit EOF, not
         * an error (POSIX read returns 0 there). */
        if (err == ERROR_BROKEN_PIPE || err == ERROR_HANDLE_EOF) {
            return 0;
        }
        errno = gs_win_error_to_errno(err);
        return -1;
    }
    return (ssize_t)done;
}

ssize_t write(int fd, const void *buf, size_t count) {
    HANDLE h;
    int kind, flags;
    if (gs_win_fd_get(fd, &h, &kind, &flags)) {
        errno = EBADF;
        return -1;
    }
    if (count == 0) {
        return 0;
    }
    DWORD chunk = count > 0x40000000u ? 0x40000000u : (DWORD)count;
    DWORD done = 0;
    if (!WriteFile(h, buf, chunk, &done, 0)) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return (ssize_t)done;
}

int close(int fd) {
    HANDLE h;
    int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0)) {
        errno = EBADF;
        return -1;
    }
    /* The slot goes first (the churn invariant: no live table entry
     * names a closing handle), then the kernel handle. */
    if (gs_win_fd_close(fd)) {
        errno = EBADF;
        return -1;
    }
    if (kind == GS_WIN_FD_SOCKET) {
        if (wsa_closesocket((SOCKET)h) != 0) {
            errno = wsa_to_errno(WSAGetLastError());
            return -1;
        }
    } else if (!CloseHandle(h)) {
        /* The descriptor is gone either way; POSIX close cannot be
         * retried on EBADF, and the kernel error is the honest one. */
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return 0;
}

_Static_assert(SEEK_SET == FILE_BEGIN && SEEK_CUR == FILE_CURRENT &&
                   SEEK_END == FILE_END,
               "SEEK_* must name the SetFilePointer origins");

off_t lseek(int fd, off_t offset, int whence) {
    HANDLE h;
    int kind, flags;
    if (gs_win_fd_get(fd, &h, &kind, &flags)) {
        errno = EBADF;
        return -1;
    }
    if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) {
        errno = EINVAL;
        return -1;
    }
    LONG low = (LONG)(long long)offset;
    LONG high = (LONG)((long long)offset >> 32);
    DWORD res = SetFilePointer(h, low, &high, (DWORD)whence);
    if (res == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return (off_t)(((unsigned long long)(DWORD)res) |
                   ((unsigned long long)(DWORD)high << 32));
}

int pipe(int fds[2]) {
    if (!fds) {
        errno = EINVAL;
        return -1;
    }
    HANDLE r = 0, w = 0;
    if (!CreatePipe(&r, &w, 0, 0)) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    /* Design 3.4: inheritance is cleared explicitly. Nothing spawns a
     * child in S8, so no handle should carry HANDLE_FLAG_INHERIT. */
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(w, HANDLE_FLAG_INHERIT, 0);
    int rfd = gs_win_fd_alloc(r, GS_WIN_FD_FILE, O_RDONLY);
    if (rfd >= 0) {
        int wfd = gs_win_fd_alloc(w, GS_WIN_FD_FILE, O_WRONLY);
        if (wfd >= 0) {
            fds[0] = rfd;
            fds[1] = wfd;
            return 0;
        }
    }
    /* Roll back: the entries first, then the handles. */
    if (rfd >= 0) {
        gs_win_fd_close(rfd);
    }
    CloseHandle(r);
    CloseHandle(w);
    errno = ENOMEM;
    return -1;
}

int dup2(int oldfd, int newfd) {
    /* POSIX: when oldfd == newfd return newfd without closing it,
     * after validating oldfd (os/linux/process.c wording). */
    if (oldfd == newfd) {
        int fdflags;
        if (gs_win_fd_get_fdflags(oldfd, &fdflags)) {
            errno = EBADF;
            return -1;
        }
        return newfd;
    }
    HANDLE h;
    int kind, flags;
    if (gs_win_fd_get(oldfd, &h, &kind, &flags)) {
        errno = EBADF;
        return -1;
    }
    HANDLE dup = 0;
    if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup,
                         0, FALSE, DUPLICATE_SAME_ACCESS)) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    if (gs_win_fd_put(newfd, dup, kind, flags)) {
        CloseHandle(dup);
        errno = EBADF;
        return -1;
    }
    return newfd;
}
