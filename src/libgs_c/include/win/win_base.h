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

/* Threads for the fd-churn stress test and the pthread layer (Task 6). */
typedef void *LPSECURITY_ATTRIBUTES;
typedef DWORD WINAPI (*LPTHREAD_START_ROUTINE)(LPVOID);
HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES attrs, size_t stack_size,
                           LPTHREAD_START_ROUTINE start, LPVOID param,
                           DWORD creation_flags, LPDWORD thread_id);
DWORD WINAPI WaitForSingleObject(HANDLE handle, DWORD milliseconds);
BOOL WINAPI CloseHandle(HANDLE handle);
/* With this flag CreateThread's stack_size is the initial RESERVE, not
 * the commit (the default would commit attr->stacksize outright). */
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0x00010000UL
void _Noreturn WINAPI ExitThread(DWORD code);

/* Wait results of WaitForSingleObject; WAIT_FAILED is all-ones. */
#define WAIT_OBJECT_0 0UL
#define WAIT_TIMEOUT 0x00000102UL
#define WAIT_FAILED ((DWORD)~0UL)
#define INFINITE 0xFFFFFFFFUL

/* Sync primitives (design S8 4.7). Both an SRW lock and a condition
 * variable are a single pointer and their initialized state is all
 * zeroes: SRWLOCK_INIT is documented as {0}, and a zeroed condition
 * variable equals the state InitializeConditionVariable leaves (the
 * de-facto contract winpthreads and Wine rely on); static initializers
 * depend on it, dynamic initializers call InitializeConditionVariable
 * anyway. The SRW functions are the exclusive ones plus the shared pair
 * the rwlock needs. */
typedef struct {
    void *ptr;
} SRWLOCK;
typedef struct {
    void *ptr;
} CONDITION_VARIABLE;
typedef unsigned long ULONG;

void WINAPI InitializeConditionVariable(CONDITION_VARIABLE *cv);
void WINAPI WakeConditionVariable(CONDITION_VARIABLE *cv);
void WINAPI WakeAllConditionVariable(CONDITION_VARIABLE *cv);
BOOL WINAPI SleepConditionVariableSRW(CONDITION_VARIABLE *cv,
                                      SRWLOCK *lock, DWORD milliseconds,
                                      ULONG flags);
void WINAPI AcquireSRWLockExclusive(SRWLOCK *lock);
BOOL WINAPI TryAcquireSRWLockExclusive(SRWLOCK *lock);
void WINAPI ReleaseSRWLockExclusive(SRWLOCK *lock);
void WINAPI AcquireSRWLockShared(SRWLOCK *lock);
BOOL WINAPI TryAcquireSRWLockShared(SRWLOCK *lock);
void WINAPI ReleaseSRWLockShared(SRWLOCK *lock);

/* Named semaphores (design S8 4.14). */
#define SEMAPHORE_MODIFY_STATE 0x0002UL
#define SYNCHRONIZE 0x00100000UL
HANDLE WINAPI CreateSemaphoreW(LPSECURITY_ATTRIBUTES attrs, LONG initial,
                               LONG maximum, LPCWSTR name);
HANDLE WINAPI OpenSemaphoreW(DWORD access, BOOL inherit, LPCWSTR name);
BOOL WINAPI ReleaseSemaphore(HANDLE semaphore, LONG count, LONG *previous);

/* LARGE_INTEGER and FILETIME (moved up from the Task 4 block when the
 * time prototypes needed them; same layout). */
typedef unsigned short WORD;
typedef size_t DWORD_PTR;
typedef union {
    struct {
        DWORD low;
        DWORD high;
    } u;
    long long quad;
} LARGE_INTEGER;
typedef struct {
    DWORD low;
    DWORD high;
} FILETIME;

/* Sleep: the nanosleep backend (Task 5), also the stress test. */
void WINAPI Sleep(DWORD milliseconds);

/* High-resolution monotonic clock and wall clock (Task 5). */
BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *counter);
BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *frequency);
void WINAPI GetSystemTimePreciseAsFileTime(FILETIME *file_time);

/* fd table API (os/windows/fd.c). The kinds are the public contract of
 * the table: a successful gs_win_fd_get names one of these. */
enum gs_win_fd_kind {
    GS_WIN_FD_CLOSED = 0,
    GS_WIN_FD_FILE,
    GS_WIN_FD_SOCKET,
    GS_WIN_FD_STD
};

#define FD_CLOEXEC 1

int gs_win_fd_alloc(HANDLE handle, int kind, int flags);
int gs_win_fd_get(int fd, HANDLE *out_handle, int *out_kind, int *out_flags);
int gs_win_fd_close(int fd);
void gs_win_fd_init_std(void);
int gs_win_fd_is_console(int fd);

/* Task 4 plumbing: put replaces a slot outright (dup2 - a displaced
 * entry's HANDLE is closed under the same critical section, and the
 * new entry always starts with FD_CLOEXEC cleared); fdflags is the
 * F_GETFD/F_SETFD word, flags the F_GETFL/F_SETFL status word. */
int gs_win_fd_put(int fd, HANDLE handle, int kind, int flags);
int gs_win_fd_get_fdflags(int fd, int *out);
int gs_win_fd_set_fdflags(int fd, int flags);
/* The F_SETFL status word has no setter (fix round 1, review m3):
 * F_GETFL rides gs_win_fd_get, the word is never rewritten. */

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

/* GetLastError: the errno mapping lives in os/windows/errors.c. */
DWORD WINAPI GetLastError(void);

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

/* Process heap for the allocations the libc makes before its own
 * malloc exists (argv), or that must outlive any arena. */
HANDLE WINAPI GetProcessHeap(void);
LPVOID WINAPI HeapAlloc(HANDLE heap, DWORD flags, size_t bytes);
BOOL WINAPI HeapFree(HANDLE heap, DWORD flags, LPVOID memory);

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

/* ---- Task 4: files, dirs, stat, process, env ----
 * Everything below stays inside kernel32.dll (design S8 4.3). */

/* File access, share and attribute bits (CreateFileW). */
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 0x00000001UL
#define FILE_SHARE_WRITE 0x00000002UL
#define FILE_SHARE_DELETE 0x00000004UL
#define FILE_READ_ATTRIBUTES 0x00000080UL
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010UL
#define FILE_ATTRIBUTE_NORMAL 0x00000080UL
#define FILE_FLAG_BACKUP_SEMANTICS 0x02000000UL
#define INVALID_FILE_ATTRIBUTES ((DWORD)0xFFFFFFFF)

/* Creation disposition of CreateFileW. */
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define TRUNCATE_EXISTING 5

/* SetFilePointer origins; the SEEK_* values of unistd.h name the same
 * numbers (asserted in os/windows/file.c). */
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define FILE_END 2
#define INVALID_SET_FILE_POINTER ((DWORD)0xFFFFFFFF)
#define NO_ERROR 0

/* GetFileType. */
#define FILE_TYPE_UNKNOWN 0
#define FILE_TYPE_DISK 1
#define FILE_TYPE_CHAR 2
#define FILE_TYPE_PIPE 3

/* SetHandleInformation / DuplicateHandle. */
#define HANDLE_FLAG_INHERIT 0x00000001UL
#define MOVEFILE_REPLACE_EXISTING 0x00000001UL
#define DUPLICATE_SAME_ACCESS 0x00000002UL

#define MAX_PATH 260

/* The error codes our calls can produce; the full mapping table lives
 * in os/windows/errors.c (design S8 4.4). */
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_HANDLE 6
#define ERROR_NO_MORE_FILES 18
#define ERROR_NOT_SAME_DEVICE 17
#define ERROR_SHARING_VIOLATION 32
#define ERROR_LOCK_VIOLATION 33
#define ERROR_HANDLE_EOF 38
#define ERROR_DISK_FULL 39
#define ERROR_INVALID_PARAMETER 87
#define ERROR_BROKEN_PIPE 109
#define ERROR_NEGATIVE_SEEK 131
#define ERROR_INVALID_NAME 123
#define ERROR_DIR_NOT_EMPTY 145
#define ERROR_ALREADY_EXISTS 183
#define ERROR_FILE_EXISTS 80

/* The x64 SYSTEM_INFO layout: the two leading WORDs pack into one
 * DWORD, pointers are 8 bytes and dwActiveProcessorMask is DWORD_PTR
 * (8 bytes on LLP64). Only page_size and number_of_processors are
 * read (design S8 3.1, sysconf). */
typedef struct {
    DWORD oem_id;
    DWORD page_size;
    LPVOID min_app_address;
    LPVOID max_app_address;
    DWORD_PTR active_processor_mask;
    DWORD number_of_processors;
    DWORD processor_type;
    DWORD allocation_granularity;
    WORD processor_level;
    WORD processor_revision;
} SYSTEM_INFO;

/* The directory-entry structures the file layer reads back. The real
 * win64 layouts - every member is DWORD/WCHAR aligned, so the offsets
 * are the sum of the member sizes above. */
typedef struct {
    DWORD attributes;
    FILETIME creation;
    FILETIME last_access;
    FILETIME last_write;
    DWORD size_high;
    DWORD size_low;
    DWORD reserved0;
    DWORD reserved1;
    WCHAR name[MAX_PATH];
    WCHAR alternate[14];
} WIN32_FIND_DATAW;

typedef struct {
    DWORD attributes;
    FILETIME creation;
    FILETIME last_access;
    FILETIME last_write;
    DWORD volume_serial;
    DWORD size_high;
    DWORD size_low;
    DWORD number_of_links;
    DWORD index_high;
    DWORD index_low;
} BY_HANDLE_FILE_INFORMATION;

HANDLE WINAPI CreateFileW(LPCWSTR name, DWORD access, DWORD share,
                          LPSECURITY_ATTRIBUTES attrs, DWORD disposition,
                          DWORD flags, HANDLE template_file);
BOOL WINAPI ReadFile(HANDLE file, LPVOID buffer, DWORD bytes, LPDWORD read,
                     LPVOID overlapped);
DWORD WINAPI SetFilePointer(HANDLE file, LONG distance, LONG *high,
                            DWORD origin);
BOOL WINAPI FlushFileBuffers(HANDLE file);
BOOL WINAPI DeleteFileW(LPCWSTR path);
BOOL WINAPI CreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES attrs);
BOOL WINAPI RemoveDirectoryW(LPCWSTR path);
BOOL WINAPI MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags);
HANDLE WINAPI FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW *data);
BOOL WINAPI FindNextFileW(HANDLE find, WIN32_FIND_DATAW *data);
BOOL WINAPI FindClose(HANDLE find);
BOOL WINAPI GetFileInformationByHandle(HANDLE file,
                                       BY_HANDLE_FILE_INFORMATION *info);
BOOL WINAPI GetFileTime(HANDLE file, FILETIME *created, FILETIME *accessed,
                        FILETIME *written);
DWORD WINAPI GetFileType(HANDLE file);
BOOL WINAPI CreatePipe(HANDLE *read_pipe, HANDLE *write_pipe,
                       LPSECURITY_ATTRIBUTES attrs, DWORD size);
BOOL WINAPI SetHandleInformation(HANDLE object, DWORD mask, DWORD flags);
BOOL WINAPI DuplicateHandle(HANDLE source_process, HANDLE source,
                            HANDLE target_process, HANDLE *target,
                            DWORD access, BOOL inherit, DWORD options);
HANDLE WINAPI GetCurrentProcess(void);
DWORD WINAPI GetCurrentProcessId(void);
DWORD WINAPI GetCurrentThreadId(void);
BOOL WINAPI SwitchToThread(void);
void WINAPI GetSystemInfo(SYSTEM_INFO *info);

int WINAPI MultiByteToWideChar(UINT code_page, DWORD flags, LPCSTR src,
                               int src_bytes, LPWSTR dst, int dst_chars);

/* The process environment: read once into the public UTF-8 vector
 * (os/windows/env.c), then kept in sync through the narrow API. */
WCHAR * WINAPI GetEnvironmentStringsW(void);
BOOL WINAPI FreeEnvironmentStringsW(WCHAR *block);
BOOL WINAPI SetEnvironmentVariableW(LPCWSTR name, LPCWSTR value);

#endif /* GS_WIN_BASE_H */
