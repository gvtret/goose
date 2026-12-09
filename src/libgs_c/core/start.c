#include "internal.h"

#if defined(__linux__)
#include "../thread/tcb.h"
#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>
#elif defined(GS_TARGET_WINDOWS)
#include <stdlib.h>
#include <win/win_base.h>
#endif

/*
 * The generated program keeps its own main; crt0 calls this C part.
 */
extern int main(int argc, char **argv);

char **environ;
unsigned long *__gs_auxv;

#if defined(__linux__)
/*
 * The main stack is described as at most this much, the size
 * pthread_create gives a worker by default: a raised RLIMIT_STACK must
 * not make the library claim a multi-gigabyte stack. RLIM_INFINITY and a
 * failing getrlimit both mean the cap.
 */
#define GS_MAIN_STACK_CAP (8ul * 1024ul * 1024ul)

static unsigned long main_stack_size(void) {
    struct rlimit limit;

    if (getrlimit(RLIMIT_STACK, &limit) == 0 &&
        limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < GS_MAIN_STACK_CAP) {
        return limit.rlim_cur;
    }
    return GS_MAIN_STACK_CAP;
}

void __gs_start_c(int argc, char **argv, char **envp,
                  unsigned long stack_top, unsigned long *auxv) {
    struct gs_tcb *tcb;
    /* TLS comes first: errno and every later library call live in it. */
    tcb = __gs_tls_init(stack_top);
    /*
     * The kernel maps the main stack down from the initial stack pointer
     * by at most RLIMIT_STACK, so crt0's stack_top and that limit bound
     * it. A program without a TLS image has no TCB to record them in.
     */
    if (tcb) {
        unsigned long size = main_stack_size();

        tcb->stack_lo = size < stack_top ? stack_top - size : 0;
    }
    environ = envp;
    __gs_auxv = auxv;
    exit(main(argc, argv));
}
#endif

#if defined(GS_TARGET_WINDOWS)
/*
 * The windows start-up (arch/x86_64_windows/crt0.S calls this after the
 * argv builder): std fds into the fd table and the environment into the
 * public UTF-8 vector before main touches either, then the stack bounds
 * for Task 6's pthread_create default. TLS needs no init here: errno
 * and the other __thread variables are served by the emutls provider
 * (os/windows/emutls.c).
 *
 * The PE loader starts the main thread with a full reserve (32 MiB via
 * -Wl,--stack,0x2000000; 2 MiB is the PE default), which
 * GetCurrentThreadStackLimits reports exactly (Win8+).
 */
static ULONG_PTR gs_win_stack_lo;
static ULONG_PTR gs_win_stack_hi;

/* unsigned long long, not unsigned long: on LLP64 a C unsigned long is
 * 32 bits while the reserve difference is a 64-bit ULONG_PTR, so a
 * reserve above 4 GiB would truncate (review m7, fix round 1). */
unsigned long long __gs_main_stack_size(void) {
    return (unsigned long long)(gs_win_stack_hi - gs_win_stack_lo);
}

void __gs_start_c(int argc, char **argv, char **envp,
                  unsigned long stack_top, unsigned long *auxv) {
    (void)envp;    /* windows builds its own vector (os/windows/env.c) */
    (void)stack_top;
    (void)auxv;
    gs_win_fd_init_std();
    gs_win_env_init();
    GetCurrentThreadStackLimits(&gs_win_stack_lo, &gs_win_stack_hi);
    exit(main(argc, argv));
}
#endif
