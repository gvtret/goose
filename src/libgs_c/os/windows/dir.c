/* Directories and path CRUD of the x86_64-windows target (design S8
 * 3.1): mkdir/rmdir/unlink/rename through CreateDirectoryW /
 * RemoveDirectoryW / DeleteFileW / MoveFileExW, and the dirent walk
 * through FindFirstFileW/FindNextFileW. The search pattern is
 * "<dir>\*": "." and ".." come back like getdents64 does on Linux, so
 * the fixtures see the same entries on both targets. Names leave the
 * find-data buffer as UTF-16 and cross into the public UTF-8 encoding
 * through os/windows/conv.c.
 */
#include <win/win_base.h>
#include <win/win_conv.h>

#include "errors.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* The d_type values of the Linux getdents64 that our dirent.h mirrors
 * (DT_DIR 4, DT_REG 8, DT_UNKNOWN 0); dirent.h carries no DT_ names,
 * so the numbers are spelled here. Windows knows no links in S8, so
 * nothing can be DT_LNK. */
#define GS_DT_DIR 4u
#define GS_DT_REG 8u

/* The stack buffer one path conversion uses: 1024 UTF-16 units; a
 * longer path fails EINVAL - the errno set has no ENAMETOOLONG
 * (design 4.4 maps unknown names to the codes we have). */
#define GS_WIN_PATH_CHARS 1024

struct gs_dir {
    HANDLE find;
    int first; /* FindFirstFileW already produced the first entry */
    WIN32_FIND_DATAW data;
    struct dirent entry;
};

/* The find-data name into d_name. The buffer holds 255 usable bytes
 * and a legal Windows name can need more UTF-8 than that (128 Cyrillic
 * characters are 256 bytes); the converter answers 0 on the overflow
 * and leaves the buffer unusable, so the fitting prefix is found by
 * bisecting over the source length. The record is never lost: it
 * publishes truncated at a code-point boundary instead of the empty
 * name the overflow used to produce (review I2, fix round 1). */
static int fill_name(DIR *dir) {
    char *dst = dir->entry.d_name;
    int cap = (int)sizeof dir->entry.d_name - 1;
    int n = gs_win_utf16_to_utf8(dir->data.name, -1, dst, cap);
    if (n > 0) {
        return n;
    }
    int chars = 0;
    while (dir->data.name[chars]) {
        chars++;
    }
    int lo = 1, hi = chars, best = 0;
    /* A single UTF-16 unit is at most 4 UTF-8 bytes, so one unit always
     * fits: the record cannot come out empty. */
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int got = gs_win_utf16_to_utf8(dir->data.name, mid, dst, cap);
        if (got > 0) {
            best = mid;
            n = got;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    /* Never split a surrogate pair: a trailing high surrogate whose low
     * half fell outside the prefix converts to U+FFFD, so back off one
     * unit and reconvert. */
    if (best > 1) {
        WCHAR last = dir->data.name[best - 1];
        if (last >= 0xD800 && last <= 0xDBFF) {
            n = gs_win_utf16_to_utf8(dir->data.name, best - 1, dst, cap);
            best--;
        }
    }
    return best > 0 ? n : 0;
}

static void fill_entry(DIR *dir) {
    dir->entry.d_ino = 0;
    dir->entry.d_off = 0;
    dir->entry.d_reclen = (unsigned short)sizeof(struct dirent);
    dir->entry.d_type = (dir->data.attributes & FILE_ATTRIBUTE_DIRECTORY)
        ? GS_DT_DIR : GS_DT_REG;
    int n = fill_name(dir);
    if (n < 0) {
        n = 0;
    }
    dir->entry.d_name[n] = 0;
}

DIR *opendir(const char *path) {
    WCHAR wbuf[GS_WIN_PATH_CHARS];
    WCHAR pattern[GS_WIN_PATH_CHARS + 2];
    int len = gs_win_utf8_path(path, wbuf, GS_WIN_PATH_CHARS);
    if (len <= 0) {
        errno = (len == 0 && path && !*path) ? ENOENT : EINVAL;
        return 0;
    }
    /* len counts the NUL; the path body is len - 1 units. Build
     * "<path>\*". */
    memcpy(pattern, wbuf, (size_t)(len - 1) * sizeof(WCHAR));
    int at = len - 1;
    if (at > 0 && pattern[at - 1] != '\\') {
        pattern[at++] = '\\';
    }
    pattern[at++] = '*';
    pattern[at] = 0;

    DIR *dir = (DIR *)calloc(1, sizeof(DIR));
    if (!dir) {
        errno = ENOMEM;
        return 0;
    }
    dir->find = FindFirstFileW(pattern, &dir->data);
    if (dir->find == INVALID_HANDLE_VALUE) {
        /* A regular file (or missing directory) fails here; the error
         * maps to EACCES - the S8 errno set has no ENOTDIR, and S8
         * reads directory contents only through opendir (review m5). */
        errno = gs_win_error_to_errno(GetLastError());
        free(dir);
        return 0;
    }
    dir->first = 1;
    return dir;
}

struct dirent *readdir(DIR *dir) {
    if (!dir) {
        errno = EBADF;
        return 0;
    }
    if (!dir->first && !FindNextFileW(dir->find, &dir->data)) {
        DWORD err = GetLastError();
        if (err == ERROR_NO_MORE_FILES) {
            return 0; /* clean end of the directory: errno untouched */
        }
        errno = gs_win_error_to_errno(err);
        return 0;
    }
    dir->first = 0;
    fill_entry(dir);
    return &dir->entry;
}

int closedir(DIR *dir) {
    if (!dir) {
        errno = EBADF;
        return -1;
    }
    FindClose(dir->find);
    free(dir);
    return 0;
}

int mkdir(const char *path, mode_t mode) {
    (void)mode; /* Windows ACLs are not POSIX modes: no-op, like fchmod */
    WCHAR wbuf[GS_WIN_PATH_CHARS];
    if (gs_win_utf8_path(path, wbuf, GS_WIN_PATH_CHARS) <= 0) {
        errno = (path && !*path) ? ENOENT : EINVAL;
        return -1;
    }
    if (!CreateDirectoryW(wbuf, 0)) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return 0;
}

int rmdir(const char *path) {
    WCHAR wbuf[GS_WIN_PATH_CHARS];
    if (gs_win_utf8_path(path, wbuf, GS_WIN_PATH_CHARS) <= 0) {
        errno = (path && !*path) ? ENOENT : EINVAL;
        return -1;
    }
    if (!RemoveDirectoryW(wbuf)) {
        /* Removing a non-empty directory maps to EEXIST: the errno set
         * has no ENOTEMPTY, and POSIX allows either for rmdir. */
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return 0;
}

int unlink(const char *path) {
    WCHAR wbuf[GS_WIN_PATH_CHARS];
    if (gs_win_utf8_path(path, wbuf, GS_WIN_PATH_CHARS) <= 0) {
        errno = (path && !*path) ? ENOENT : EINVAL;
        return -1;
    }
    if (!DeleteFileW(wbuf)) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return 0;
}

int rename(const char *from, const char *to) {
    WCHAR wfrom[GS_WIN_PATH_CHARS];
    WCHAR wto[GS_WIN_PATH_CHARS];
    if (gs_win_utf8_path(from, wfrom, GS_WIN_PATH_CHARS) <= 0 ||
        gs_win_utf8_path(to, wto, GS_WIN_PATH_CHARS) <= 0) {
        errno = EINVAL;
        return -1;
    }
    /* REPLACE_EXISTING: POSIX rename replaces an existing target file. */
    if (!MoveFileExW(wfrom, wto, MOVEFILE_REPLACE_EXISTING)) {
        errno = gs_win_error_to_errno(GetLastError());
        return -1;
    }
    return 0;
}
