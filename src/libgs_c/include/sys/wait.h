#ifndef GS_SYS_WAIT_H
#define GS_SYS_WAIT_H

#include <sys/types.h>

/* waitpid options (wait4 flags). */
#define WNOHANG 1
#define WUNTRACED 2
#define WCONTINUED 8

/* Status macros over the raw wait4 status int (kernel encoding, pinned
 * by Task 1: _exit(7) yields 0x700). */
#define WEXITSTATUS(status) ((int)(((status) & 0xff00) >> 8))
#define WTERMSIG(status) ((int)((status) & 0x7f))
#define WSTOPSIG(status) WEXITSTATUS(status)
#define WCOREDUMP(status) ((int)((status) & 0x80))
#define WIFEXITED(status) (((status) & 0x7f) == 0)
#define WIFSIGNALED(status) \
    (((status) & 0x7f) != 0 && ((status) & 0x7f) != 0x7f)
#define WIFSTOPPED(status) (((status) & 0xff) == 0x7f)
#define WIFCONTINUED(status) ((status) == 0xffff)

pid_t waitpid(pid_t pid, int *status, int options);
pid_t wait(int *status);

#endif
