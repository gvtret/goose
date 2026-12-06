#ifndef GS_SYS_SELECT_H
#define GS_SYS_SELECT_H

#include <stddef.h>
#include <signal.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>

#define FD_SETSIZE 1024

typedef long fd_mask;

#define NFDBITS (8 * sizeof(fd_mask))

/* The kernel's fd_set: one bit per descriptor over long words, 128
 * bytes for FD_SETSIZE 1024 on a 64-bit target. */
typedef struct {
    fd_mask fds_bits[FD_SETSIZE / NFDBITS];
} fd_set;

#define FD_SET(n, p) \
    ((p)->fds_bits[(n) / NFDBITS] |= (1UL << ((n) % NFDBITS)))
#define FD_CLR(n, p) \
    ((p)->fds_bits[(n) / NFDBITS] &= ~(1UL << ((n) % NFDBITS)))
#define FD_ISSET(n, p) \
    ((p)->fds_bits[(n) / NFDBITS] & (1UL << ((n) % NFDBITS)))
#define FD_ZERO(p) memset((p), 0, sizeof(*(p)))

/* select's timeout: the kernel modifies it in place to the time left,
 * so it is not const (Task 3 documents the deviation from POSIX's
 * "unspecified" and recomputes the remaining time on pselect6). */
struct timeval {
    long tv_sec;
    long tv_usec;
};

_Static_assert(sizeof(fd_set) == 128,
               "fd_set must hold FD_SETSIZE bits over long words");

int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
           struct timeval *timeout);
int pselect(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
            const struct timespec *timeout, const sigset_t *sigmask);

#endif
