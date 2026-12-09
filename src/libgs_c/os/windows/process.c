/* The process calls that survive without fork/exec on the
 * x86_64-windows target (design S8 3.1): getpid via
 * GetCurrentProcessId, the sysconf subset (_SC_PAGESIZE and
 * _SC_NPROCESSORS_ONLN out of GetSystemInfo), sched_yield via
 * SwitchToThread, and rand/srand ported verbatim from
 * os/linux/process.c (the linux file keeps its own copy - the windows
 * target compiles only its os files). getppid has no windows concept
 * and fails EINVAL. The fork/exec/wait group, system/popen,
 * getentropy and getrlimit are not in S8: the symbols stay absent.
 */
#include <win/win_base.h>

#include <errno.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

pid_t getpid(void) {
    return (pid_t)GetCurrentProcessId();
}

pid_t getppid(void) {
    /* No parent-process concept on windows (design 3.1): the stub
     * fails instead of inventing a number. */
    errno = EINVAL;
    return -1;
}

int sched_yield(void) {
    /* SwitchToThread returns FALSE when nothing yielded; the POSIX
     * contract only wants success, so the result is not inspected. */
    SwitchToThread();
    return 0;
}

long sysconf(int name) {
    if (name == _SC_PAGESIZE || name == _SC_NPROCESSORS_ONLN) {
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        if (name == _SC_PAGESIZE) {
            return info.page_size > 0 ? (long)info.page_size : 4096;
        }
        return info.number_of_processors > 0
            ? (long)info.number_of_processors : 1;
    }
    /* Unsupported names fail with EINVAL, as design 3.1 states ("the
     * rest - EINVAL"); the linux sysconf keeps its own -1-untouched
     * convention, parity is intentionally not carried over here
     * (review m8, fix round 1). */
    errno = EINVAL;
    return -1;
}

static unsigned int gs_rand_state;

void srand(unsigned int seed) {
    gs_rand_state = seed;
}

int rand(void) {
    gs_rand_state = gs_rand_state * 1103515245u + 12345u;
    return (int)((gs_rand_state >> 1) & RAND_MAX);
}
