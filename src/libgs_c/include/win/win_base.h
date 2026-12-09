/* Minimal WinAPI base for the libgs_c windows layer (design S8, section
 * 3.5). Anti-goal of the design: no mingw headers - every type and
 * prototype here is ours, spelled against the Win32 documentation. Only
 * kernel32 surface; later tasks extend this file, never widen the import
 * surface beyond kernel32.dll + ws2_32.dll.
 *
 * LLP64 note: on x86-64 Windows `long` is 32-bit, so DWORD is
 * `unsigned long` and pointers are 64-bit - the exact opposite of the
 * LP64 host the library is developed on.
 */
#ifndef GS_WIN_BASE_H
#define GS_WIN_BASE_H

#include <stddef.h> /* size_t: a compiler header, available under -nostdinc */

typedef void *HANDLE;
typedef unsigned long DWORD;
typedef int BOOL;
typedef unsigned int UINT;
typedef long LONG;
typedef unsigned short WCHAR;
typedef WCHAR *LPWSTR;
typedef const WCHAR *LPCWSTR;
typedef char *LPSTR;
typedef const char *LPCSTR;
typedef BOOL *LPBOOL;
typedef DWORD *LPDWORD;
typedef void *LPVOID;
typedef const void *LPCVOID;

#define WINAPI __stdcall

/* INVALID_HANDLE_VALUE sentinel for kernel32 calls. */
#define INVALID_HANDLE_VALUE ((HANDLE)~(size_t)0)

/* Memory: the VirtualAlloc granter of gs_os_alloc (os/windows/mman.c). */
#define MEM_COMMIT 0x00001000UL
#define MEM_RESERVE 0x00002000UL
#define MEM_RELEASE 0x00008000UL
#define PAGE_READWRITE 0x00000004UL
LPVOID WINAPI VirtualAlloc(LPVOID address, size_t size, DWORD type,
                           DWORD protect);
BOOL WINAPI VirtualFree(LPVOID address, size_t size, DWORD type);

/* fd table and std handles: GetConsoleMode tells console from pipe for
 * the buffering decision (design 4.12: no public isatty). */
BOOL WINAPI GetConsoleMode(HANDLE handle, LPDWORD mode);

/* Threads for the fd-churn stress test (kernel32 only; the full pthread
 * layer lands in Task 6). */
typedef void *LPSECURITY_ATTRIBUTES;
typedef DWORD WINAPI (*LPTHREAD_START_ROUTINE)(LPVOID);
HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES attrs, size_t stack_size,
                           LPTHREAD_START_ROUTINE start, LPVOID param,
                           DWORD creation_flags, LPDWORD thread_id);
DWORD WINAPI WaitForSingleObject(HANDLE handle, DWORD milliseconds);
BOOL WINAPI CloseHandle(HANDLE handle);

/* Sleep: used by the stress test only. */
void WINAPI Sleep(DWORD milliseconds);

/* fd table API (os/windows/fd.c). The kinds are the public contract of
 * the table: a successful gs_win_fd_get names one of these. */
enum gs_win_fd_kind {
    GS_WIN_FD_CLOSED = 0,
    GS_WIN_FD_FILE,
    GS_WIN_FD_SOCKET,
    GS_WIN_FD_STD
};

int gs_win_fd_alloc(HANDLE handle, int kind, int flags);
int gs_win_fd_get(int fd, HANDLE *out_handle, int *out_kind, int *out_flags);
int gs_win_fd_close(int fd);
void gs_win_fd_init_std(void);
int gs_win_fd_is_console(int fd);

/* The stack limits of the calling thread (Win8+). The Win32 signature is
 * two out-pointers, LowLimit and HighLimit; a stack size is their
 * difference. The windows start-up that reads them lands in Task 4
 * (core/start.c has no windows branch until then). */
typedef size_t ULONG_PTR;
void WINAPI GetCurrentThreadStackLimits(ULONG_PTR *low_limit,
                                        ULONG_PTR *high_limit);

#define TLS_OUT_OF_INDEXES ((DWORD)0xFFFFFFFF)
#define HEAP_ZERO_MEMORY 0x00000008UL

/* WideCharToMultiByte code page: UTF-8, the library's public encoding. */
#define CP_UTF8 65001u

/* GetStdHandle handles (negative DWORDs). */
#define STD_INPUT_HANDLE ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE ((DWORD)-12)

/* Process heap for the allocations the libc makes before its own
 * malloc exists (argv), or that must outlive any arena. */
HANDLE WINAPI GetProcessHeap(void);
LPVOID WINAPI HeapAlloc(HANDLE heap, DWORD flags, size_t bytes);

LPCWSTR WINAPI GetCommandLineW(void);

int WINAPI WideCharToMultiByte(UINT code_page, DWORD flags, LPCWSTR src,
                               int src_len, LPSTR dst, int dst_bytes,
                               LPCSTR default_char, LPBOOL used_default);

HANDLE WINAPI GetStdHandle(DWORD which);
BOOL WINAPI WriteFile(HANDLE file, LPCVOID buffer, DWORD bytes,
                      LPDWORD written, LPVOID overlapped);

void _Noreturn WINAPI ExitProcess(UINT code);

/* TLS slots: the storage under our emutls provider (os/windows/emutls.c). */
LPVOID WINAPI TlsAlloc(void);
LPVOID WINAPI TlsGetValue(DWORD index);
BOOL WINAPI TlsSetValue(DWORD index, LPVOID value);
BOOL WINAPI TlsFree(DWORD index);

#endif /* GS_WIN_BASE_H */
