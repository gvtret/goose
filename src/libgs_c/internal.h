#ifndef GS_INTERNAL_H
#define GS_INTERNAL_H

#include <stddef.h>

#if defined(GS_TARGET_WINDOWS)
/* struct timespec of the deadline helper below. */
#include <time.h>
#endif

/*
 * A private header for symbols shared between translation units or
 * defined in assembly. Public headers stay under include/.
 */

/* arch/x86_64/syscall.S: the syscall instruction every wrapper calls. */
long __gs_syscall6(long number, long a1, long a2, long a3,
                   long a4, long a5, long a6);

/* arch/{x86_64,aarch64}/fork.S: fork() via clone(SIGCHLD, 0); the child
 * path calls __gs_fork_child and the trampoline returns 0 to the caller. */
long __gs_fork(void);
int __gs_fork_child(void);

/* Called from _start in arch/x86_64/crt0.S. */
void __gs_start_c(int argc, char **argv, char **envp,
                  unsigned long stack_top, unsigned long *auxv);

/* The auxiliary vector saved by __gs_start_c; NULL before that runs. */
extern unsigned long *__gs_auxv;

/* The current thread's TCB; valid after __gs_tls_init. */
void *__gs_tcb_self(void);

/*
 * The calling thread's monotonic record id: the lock-owner key for
 * stdio (stdio/file.c) and anything else that must survive record
 * reuse. Returns 0 without a record (an unbootstrapped thread owns
 * nothing); assigned ids start at 1, so 0 stays the "no owner" value.
 */
unsigned long __gs_tcb_id(void);

/* OS hooks the core allocator uses; the Linux layer implements them. */
void *gs_os_alloc(size_t size);
void gs_os_free(void *ptr, size_t size);

#if defined(GS_TARGET_WINDOWS)
/* The windows start-up and environment (os/windows/env.c, core/start.c).
 * __gs_main_stack_size feeds pthread_create's default in Task 6. */
void gs_win_env_init(void);
unsigned long long __gs_main_stack_size(void);

/* Relative millisecond count from the clock's now to the absolute
 * deadline (os/windows/pthread.c): 0 when it has passed, INFINITE when
 * the wait cannot time out. The nanosecond remainder rounds up, so a
 * deadline closer than one millisecond still waits. Callers pass the
 * clock their deadline was built on: the cond timedwait its cond
 * clock (realtime by default), the unnamed sem timedwait realtime. */
unsigned long gs_win_deadline_ms(int clockid,
                                 const struct timespec *deadline);
#endif

/* The libc abort path with an optional message; defined beside abort in
 * os/<target>/syscalls.c. Not public API (the generated runtime declares
 * its own gs_panic, so it must not live in a shared public header). */
void gs_panic(const char *msg) __attribute__((noreturn));

/*
 * Flush the calling thread's allocator cache into the global class lists
 * and disable it. pthread_exit calls it after the key destructors and
 * before the TCB and TLS block are unmapped, so a worker does not leave
 * cached blocks behind in memory nobody will reuse. Not public API: the
 * bare target builds no cache and no threads, so nothing calls it there.
 */
void __gs_malloc_thread_cleanup(void);

/* The kernel's struct sigaction, exchanged verbatim by os/linux/
 * signal.c with rt_sigaction. The layout is identical on x86-64 and
 * aarch64 (handler, flags, restorer, mask; the sigsetsize argument
 * is 8), so one declaration serves both targets; only the fields the
 * kernel reads differ, which is why the restorer rule is per-arch in
 * signal.c and not here. test/freestanding/abi_test.py asserts these
 * offsets through this header. */
struct gs_kernel_sigaction {
    void *handler;
    unsigned long flags;
    void *restorer;
    unsigned long mask;
};

_Static_assert(sizeof(struct gs_kernel_sigaction) == 32,
               "kernel sigaction must be 32 bytes on both targets");
_Static_assert(offsetof(struct gs_kernel_sigaction, flags) == 8,
               "kernel sigaction flags must be at offset 8");
_Static_assert(offsetof(struct gs_kernel_sigaction, restorer) == 16,
               "kernel sigaction restorer must be at offset 16");
_Static_assert(offsetof(struct gs_kernel_sigaction, mask) == 24,
               "kernel sigaction mask must be at offset 24");

#endif
