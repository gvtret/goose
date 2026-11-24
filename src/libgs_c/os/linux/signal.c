#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <errno.h>
#include <stddef.h>

#include "internal.h"

#define GS_KERNEL_SIGSET_SIZE 8

struct gs_kernel_sigaction {
    void *handler;
    unsigned long flags;
    void *restorer;
    unsigned long mask;
};

void __gs_restore_rt(void);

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
        kernel.flags = action->sa_flags | SA_RESTORER;
        kernel.restorer = (void *)&__gs_restore_rt;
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
        old->sa_flags = previous.flags & ~SA_RESTORER;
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
