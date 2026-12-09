/* The GetLastError -> errno mapping of the x86_64-windows target
 * (design S8 4.4): every kernel32 call we make can produce only the
 * codes below; anything else is EIO. WSAGetLastError joins through the
 * same table in Task 7 - the WSA codes overlap the DOS ones for the
 * socket cases it names (WSAEWOULDBLOCK 10035 etc.), which that task
 * documents. */
#ifndef GS_WIN_ERRORS_H
#define GS_WIN_ERRORS_H

#include <win/win_base.h>

int gs_win_error_to_errno(DWORD code);

#endif /* GS_WIN_ERRORS_H */
