#ifndef GS_POLL_H
#define GS_POLL_H

#include <stddef.h>
#include <signal.h>
#include <sys/types.h>
#include <time.h>

typedef unsigned long nfds_t;

/* poll events and revents (kernel values). */
#define POLLIN 0x001
#define POLLPRI 0x002
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010
#define POLLNVAL 0x020
#define POLLRDNORM 0x040
#define POLLRDBAND 0x080
#define POLLWRNORM 0x100
#define POLLWRBAND 0x200

/* Kernel-compatible pollfd: 8 bytes, fd at 0, events at 4, revents at
 * 6 (Task 1 probe). */
struct pollfd {
    int fd;
    short events;
    short revents;
};

_Static_assert(sizeof(struct pollfd) == 8,
               "struct pollfd must match the kernel layout");
_Static_assert(offsetof(struct pollfd, events) == 4,
               "pollfd events offset must match the kernel layout");

int poll(struct pollfd *fds, nfds_t nfds, int timeout);
int ppoll(struct pollfd *fds, nfds_t nfds, const struct timespec *timeout,
          const sigset_t *sigmask);

#endif
