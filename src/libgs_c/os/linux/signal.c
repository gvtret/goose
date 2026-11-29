#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <errno.h>
#include <stddef.h>

#include "internal.h"

#define GS_KERNEL_SIGSET_SIZE 8

#if defined(__x86_64__)
/* arch/x86_64/sigreturn.S: the rt_sigreturn trampoline SA_RESTORER
 * names. arm64 has no such trampoline to name: it returns from the
 * handler through the one the kernel placed in the signal frame, so
 * there the restorer slot stays null and the bit is only a caller-set
 * flag the kernel stores and returns as it is (measured with
 * qemu-aarch64 10.1, 2026-11-28). */
void __gs_restore_rt(void);
#endif

static long checked(long result) {
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return result;
}

int sigaction(int sig, const struct sigaction *action,
              struct sigaction *old) {
    struct gs_kernel_sigaction kernel;
    struct gs_kernel_sigaction previous;
    struct gs_kernel_sigaction *kernel_ptr = 0;
    struct gs_kernel_sigaction *previous_ptr = old ? &previous : 0;

    if (action) {
        kernel.handler = (action->sa_flags & SA_SIGINFO)
                             ? (void *)(action->sa_sigaction)
                             : (void *)(action->sa_handler);
#if defined(__x86_64__)
        kernel.flags = action->sa_flags | SA_RESTORER;
        kernel.restorer = (void *)&__gs_restore_rt;
#elif defined(__aarch64__)
        /* arm64: neither the flag nor the pointer - the trampoline the
         * kernel placed in the signal frame returns for us. */
        kernel.flags = action->sa_flags;
        kernel.restorer = 0;
#else
#error "libgs_c signal: sigaction has no kernel layout for this architecture"
#endif
        kernel.mask = action->sa_mask;
        kernel_ptr = &kernel;
    }

    long result = checked(__gs_syscall6(SYS_rt_sigaction, sig,
                                        (long)kernel_ptr,
                                        (long)previous_ptr,
                                        GS_KERNEL_SIGSET_SIZE, 0, 0));
    if (result < 0) {
        return (int)result;
    }
    if (old) {
        old->sa_handler = (void (*)(int))previous.handler;
#if defined(__x86_64__)
        /* The kernel forces the bit it uses for the rt_sigreturn
         * trampoline, and glibc never exposes it: strip it on x86 only.
         * arm64 stores the caller's flags verbatim, so a bit the caller
         * set must come back (t_signal.c checks both halves). */
        old->sa_flags = previous.flags & ~SA_RESTORER;
#elif defined(__aarch64__)
        old->sa_flags = previous.flags;
#else
#error "libgs_c signal: sigaction has no kernel layout for this architecture"
#endif
        old->sa_restorer = (void (*)(void))previous.restorer;
        old->sa_mask = previous.mask;
    }
    return 0;
}

int sigaltstack(const stack_t *stack, stack_t *old) {
    return (int)checked(__gs_syscall6(SYS_sigaltstack, (long)stack, (long)old,
                                      0, 0, 0, 0));
}

int sigemptyset(sigset_t *set) {
    *set = 0;
    return 0;
}

int sigaddset(sigset_t *set, int sig) {
    if (sig <= 0 || sig > 64) {
        errno = EINVAL;
        return -1;
    }
    *set |= (sigset_t)1 << (sig - 1);
    return 0;
}

int sigprocmask(int how, const sigset_t *set, sigset_t *old) {
    unsigned long mask = set ? *set : 0;
    unsigned long previous = 0;
    long result = checked(__gs_syscall6(SYS_rt_sigprocmask, how,
                                        set ? (long)&mask : 0,
                                        old ? (long)&previous : 0,
                                        GS_KERNEL_SIGSET_SIZE, 0, 0));
    if (result < 0) {
        return (int)result;
    }
    if (old) {
        *old = previous;
    }
    return 0;
}

int kill(int pid, int sig) {
    return (int)checked(__gs_syscall6(SYS_kill, pid, sig, 0, 0, 0, 0));
}

int raise(int sig) {
    /* POSIX: the signal goes to the calling thread, so tgkill with the
     * process id and this thread's id, not kill(getpid(), sig), which may
     * deliver it to any thread that leaves it unblocked. */
    long pid = __gs_syscall6(SYS_getpid, 0, 0, 0, 0, 0, 0);
    if (pid < 0) {
        errno = (int)-pid;
        return -1;
    }
    long tid = __gs_syscall6(SYS_gettid, 0, 0, 0, 0, 0, 0);
    if (tid < 0) {
        errno = (int)-tid;
        return -1;
    }
    return (int)checked(__gs_syscall6(SYS_tgkill, pid, tid, sig, 0, 0, 0));
}
