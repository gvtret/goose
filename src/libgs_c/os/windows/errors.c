/* The GetLastError -> errno mapping of the x86_64-windows target
 * (design S8 4.4): every kernel32 call we make can produce only the
 * codes below; anything else is EIO. WSAGetLastError joins through the
 * same table in Task 7 - the WSA codes overlap the DOS ones for the
 * socket cases it names (WSAEWOULDBLOCK 10035 etc.), which that task
 * documents. */
#include <win/win_base.h>

#include <errno.h>

int gs_win_error_to_errno(DWORD code) {
    switch (code) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_NAME:
    case ERROR_NO_MORE_FILES:
        return ENOENT;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        return EACCES;
    case ERROR_INVALID_HANDLE:
        return EBADF;
    case ERROR_INVALID_PARAMETER:
    case ERROR_NEGATIVE_SEEK:
    case ERROR_NOT_SAME_DEVICE:
        return EINVAL;
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS:
    case ERROR_DIR_NOT_EMPTY:
        return EEXIST;
    case ERROR_DISK_FULL:
        return ENOSPC;
    default:
        return EIO;
    }
}
