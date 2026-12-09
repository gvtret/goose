/* fd table for the x86_64-windows target.
 *
 * Design S8 4.12: a single table int fd -> {HANDLE, kind, flags}.
 * std fds 0/1/2 are allocated only when GetStdHandle returns a valid
 * handle (not NULL / INVALID_HANDLE_VALUE). GetConsoleMode decides
 * console vs pipe for the buffering decisions; there is no public isatty.
 *
 * Review Focus 1 (fd lifetime): the table is guarded by a lock so a
 * concurrent lookup thread cannot observe a reused fd while close/open
 * churn is in progress.
 */
#include <win/win_base.h>
#include <stddef.h>

#define GS_WIN_FD_MAX 64

typedef enum { GS_WIN_FD_CLOSED = 0, GS_WIN_FD_FILE, GS_WIN_FD_SOCKET,
               GS_WIN_FD_STD } gs_win_fd_kind;

struct gs_win_fd_entry {
    HANDLE handle;
    gs_win_fd_kind kind;
    int flags;
};

static struct gs_win_fd_entry gs_win_fd_table[GS_WIN_FD_MAX];
static int gs_win_fd_next = 3;
static volatile unsigned gs_win_fd_lock;

static void gs_win_fd_acquire(void)
{
    while (__atomic_exchange_n(&gs_win_fd_lock, 1u, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&gs_win_fd_lock, __ATOMIC_RELAXED)) {
            /* spin */
        }
    }
}

static void gs_win_fd_release(void)
{
    __atomic_store_n(&gs_win_fd_lock, 0u, __ATOMIC_RELEASE);
}

/* Allocate a new fd slot. Returns -1 if the table is full.
 * The lock serialises concurrent alloc/close so a fd cannot be reused
 * while a lookup thread is still observing the old handle. */
int gs_win_fd_alloc(HANDLE handle, int kind, int flags)
{
    int fd;
    gs_win_fd_acquire();
    fd = gs_win_fd_next;
    /* Find a free slot. */
    for (fd = 3; fd < GS_WIN_FD_MAX; fd++) {
        if (gs_win_fd_table[fd].kind == GS_WIN_FD_CLOSED) {
            break;
        }
    }
    if (fd >= GS_WIN_FD_MAX) {
        gs_win_fd_release();
        return -1;
    }
    gs_win_fd_table[fd].handle = handle;
    gs_win_fd_table[fd].kind = kind;
    gs_win_fd_table[fd].flags = flags;
    if (fd >= gs_win_fd_next) {
        gs_win_fd_next = fd + 1;
    }
    gs_win_fd_release();
    return fd;
}

/* Look up the entry for an fd. Returns 0 on success, -1 if closed. */
int gs_win_fd_get(int fd, HANDLE *out_handle, int *out_kind,
                  int *out_flags)
{
    int rc = -1;
    if (fd < 0 || fd >= GS_WIN_FD_MAX) return -1;
    gs_win_fd_acquire();
    if (gs_win_fd_table[fd].kind != GS_WIN_FD_CLOSED) {
        if (out_handle) *out_handle = gs_win_fd_table[fd].handle;
        if (out_kind) *out_kind = (int)gs_win_fd_table[fd].kind;
        if (out_flags) *out_flags = gs_win_fd_table[fd].flags;
        rc = 0;
    }
    gs_win_fd_release();
    return rc;
}

/* Close an fd slot: clear it under the lock. The caller closes the
 * HANDLE itself. */
int gs_win_fd_close(int fd)
{
    if (fd < 0 || fd >= GS_WIN_FD_MAX) return -1;
    gs_win_fd_acquire();
    if (gs_win_fd_table[fd].kind == GS_WIN_FD_CLOSED) {
        gs_win_fd_release();
        return -1;
    }
    gs_win_fd_table[fd].handle = 0;
    gs_win_fd_table[fd].kind = GS_WIN_FD_CLOSED;
    gs_win_fd_table[fd].flags = 0;
    if (fd < gs_win_fd_next) {
        gs_win_fd_next = fd;
    }
    gs_win_fd_release();
    return 0;
}

/* Initialise the standard fds from GetStdHandle. A NULL or
 * INVALID_HANDLE_VALUE handle leaves that fd closed. */
void gs_win_fd_init_std(void)
{
    static const DWORD stds[3] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE,
                                   STD_ERROR_HANDLE };
    int i;
    for (i = 0; i < 3; i++) {
        HANDLE h = GetStdHandle(stds[i]);
        if (h == NULL || h == INVALID_HANDLE_VALUE) {
            gs_win_fd_table[i].kind = GS_WIN_FD_CLOSED;
            continue;
        }
        gs_win_fd_table[i].handle = h;
        gs_win_fd_table[i].kind = GS_WIN_FD_STD;
        gs_win_fd_table[i].flags = 0;
    }
}

/* Console vs pipe/file decision for buffering: GetConsoleMode. */
int gs_win_fd_is_console(int fd)
{
    HANDLE h;
    DWORD mode;
    if (gs_win_fd_get(fd, &h, 0, 0) != 0) return 0;
    return GetConsoleMode(h, &mode) ? 1 : 0;
}