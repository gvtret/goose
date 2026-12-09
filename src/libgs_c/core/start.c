#include "internal.h"

#if defined(__linux__)
#include "../thread/tcb.h"
#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

#if defined(GS_TARGET_WINDOWS)
#include <win/win_base.h>
#endif

/* The generated program keeps its own main; crt0 calls this C part. */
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
#endif

#if defined(GS_TARGET_WINDOWS)
/* The main stack reserve comes from the PE SizeOfStackReserve recorded in
 * Task 1 (2 MiB default, raised via -Wl,--stack); there is no getrlimit
 * on Windows (design 4.17). */
#define GS_MAIN_STACK_CAP (2ul * 1024ul * 1024ul)

static unsigned long main_stack_size(void) {
    /* GetCurrentThreadStackLimits is Win8+; fall back to the constant. */
    GS_STACK_LIMITS limits;
    GetCurrentThreadStackLimits(&limits);
    if (limits.limit != 0 && limits.limit < GS_MAIN_STACK_CAP) {
        return (unsigned long)limits.limit;
    }
    return GS_MAIN_STACK_CAP;
}
#endif

#if defined(__linux__)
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
void __gs_start_c(int argc, char **argv, char **envp,
                  unsigned long stack_top, unsigned long *auxv) {
    (void)stack_top;
    environ = envp;
    __gs_auxv = auxv;
    exit(main(argc, argv));
}
#endif