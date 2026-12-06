#include <netinet/in.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/uio.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"

/* Every wrapper returns -1 and records the kernel's -errno; EINTR is
 * never retried here, the caller sees it (design 4.11). */
static long checked(long result) {
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return result;
}

int socket(int domain, int type, int protocol) {
    return (int)checked(__gs_syscall6(SYS_socket, domain, type, protocol,
                                      0, 0, 0));
}

int socketpair(int domain, int type, int protocol, int sv[2]) {
    return (int)checked(__gs_syscall6(SYS_socketpair, domain, type,
                                      protocol, (long)sv, 0, 0));
}

int bind(int fd, const struct sockaddr *addr, socklen_t addrlen) {
    return (int)checked(__gs_syscall6(SYS_bind, fd, (long)addr,
                                      (long)addrlen, 0, 0, 0));
}

int listen(int fd, int backlog) {
    return (int)checked(__gs_syscall6(SYS_listen, fd, backlog, 0, 0, 0, 0));
}

int accept(int fd, struct sockaddr *addr, socklen_t *addrlen) {
    return (int)checked(__gs_syscall6(SYS_accept, fd, (long)addr,
                                      (long)addrlen, 0, 0, 0));
}

int connect(int fd, const struct sockaddr *addr, socklen_t addrlen) {
    return (int)checked(__gs_syscall6(SYS_connect, fd, (long)addr,
                                      (long)addrlen, 0, 0, 0));
}

int shutdown(int fd, int how) {
    return (int)checked(__gs_syscall6(SYS_shutdown, fd, how, 0, 0, 0, 0));
}

int getsockname(int fd, struct sockaddr *addr, socklen_t *addrlen) {
    return (int)checked(__gs_syscall6(SYS_getsockname, fd, (long)addr,
                                      (long)addrlen, 0, 0, 0));
}

int getpeername(int fd, struct sockaddr *addr, socklen_t *addrlen) {
    return (int)checked(__gs_syscall6(SYS_getpeername, fd, (long)addr,
                                      (long)addrlen, 0, 0, 0));
}

int setsockopt(int fd, int level, int optname,
               const void *optval, socklen_t optlen) {
    return (int)checked(__gs_syscall6(SYS_setsockopt, fd, level, optname,
                                      (long)optval, (long)optlen, 0));
}

int getsockopt(int fd, int level, int optname,
               void *optval, socklen_t *optlen) {
    return (int)checked(__gs_syscall6(SYS_getsockopt, fd, level, optname,
                                      (long)optval, (long)optlen, 0));
}

ssize_t send(int fd, const void *buf, size_t len, int flags) {
    return (ssize_t)checked(__gs_syscall6(SYS_sendto, fd, (long)buf,
                                          (long)len, flags, 0, 0));
}

ssize_t recv(int fd, void *buf, size_t len, int flags) {
    return (ssize_t)checked(__gs_syscall6(SYS_recvfrom, fd, (long)buf,
                                          (long)len, flags, 0, 0));
}

ssize_t sendto(int fd, const void *buf, size_t len, int flags,
               const struct sockaddr *addr, socklen_t addrlen) {
    return (ssize_t)checked(__gs_syscall6(SYS_sendto, fd, (long)buf,
                                          (long)len, flags, (long)addr,
                                          (long)addrlen));
}

ssize_t recvfrom(int fd, void *buf, size_t len, int flags,
                 struct sockaddr *addr, socklen_t *addrlen) {
    return (ssize_t)checked(__gs_syscall6(SYS_recvfrom, fd, (long)buf,
                                          (long)len, flags, (long)addr,
                                          (long)addrlen));
}

ssize_t sendmsg(int fd, const struct msghdr *msg, int flags) {
    return (ssize_t)checked(__gs_syscall6(SYS_sendmsg, fd, (long)msg,
                                          flags, 0, 0, 0));
}

ssize_t recvmsg(int fd, struct msghdr *msg, int flags) {
    return (ssize_t)checked(__gs_syscall6(SYS_recvmsg, fd, (long)msg,
                                          flags, 0, 0, 0));
}

/* poll is implemented over ppoll on both targets: aarch64 has no poll
 * syscall at all, and keeping one path on x86-64 avoids a second
 * timeout convention. A negative timeout means no timeout at all. */
int poll(struct pollfd *fds, nfds_t nfds, int timeout) {
    struct timespec ts;
    struct timespec *tsp = 0;
    if (timeout >= 0) {
        ts.tv_sec = timeout / 1000;
        ts.tv_nsec = (long)(timeout % 1000) * 1000000L;
        tsp = &ts;
    }
    return (int)checked(__gs_syscall6(SYS_ppoll, (long)fds, (long)nfds,
                                      (long)tsp, 0, 0, 0));
}

/* The ppoll wire format carries the sigset by pointer and size; our
 * sigset_t is one 64-bit word, which is the size the kernel expects. */
int ppoll(struct pollfd *fds, nfds_t nfds, const struct timespec *timeout,
          const sigset_t *sigmask) {
    return (int)checked(__gs_syscall6(SYS_ppoll, (long)fds, (long)nfds,
                                      (long)timeout, (long)sigmask,
                                      sigmask ? sizeof(sigset_t) : 0, 0));
}

/* pselect6's sixth argument is a struct { const sigset_t *ss; size_t
 * ss_len; } passed by pointer, not the mask itself. */
struct kernel_pselect_sig {
    const sigset_t *ss;
    size_t ss_len;
};

int pselect(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
            const struct timespec *timeout, const sigset_t *sigmask) {
    struct kernel_pselect_sig sig;
    sig.ss = sigmask;
    sig.ss_len = sigmask ? sizeof(sigset_t) : 0;
    return (int)checked(__gs_syscall6(SYS_pselect6, nfds, (long)readfds,
                                      (long)writefds, (long)exceptfds,
                                      (long)timeout, (long)&sig));
}

int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
           struct timeval *timeout) {
    /* select maps onto pselect6 with no mask. POSIX leaves the timeout
     * content unspecified after the call; we return the time not yet
     * elapsed, like glibc: the kernel overwrites *tsp in place, and the
     * microseconds are rounded up so a sub-microsecond remainder never
     * collapses to zero. */
    struct timespec ts;
    struct timespec *tsp = 0;
    if (timeout) {
        ts.tv_sec = timeout->tv_sec;
        ts.tv_nsec = timeout->tv_usec * 1000L;
        tsp = &ts;
    }
    long result = checked(__gs_syscall6(SYS_pselect6, nfds, (long)readfds,
                                        (long)writefds, (long)exceptfds,
                                        (long)tsp, 0));
    if (result >= 0 && timeout) {
        timeout->tv_sec = ts.tv_sec;
        timeout->tv_usec = (long)((ts.tv_nsec + 999) / 1000);
    }
    return (int)result;
}

/*
 * inet_pton / inet_ntop: pure userspace conversions over the network
 * byte-order address bytes. inet_pton returns 1 on a valid address, 0
 * on a parse failure and -1 on an unsupported family.
 */

static int parse_hex_word(const char *p, const char *end, unsigned *value) {
    if (end - p < 1 || end - p > 4) {
        return 0;
    }
    unsigned v = 0;
    for (const char *q = p; q < end; q++) {
        unsigned d;
        if (*q >= '0' && *q <= '9') {
            d = (unsigned)(*q - '0');
        } else if (*q >= 'a' && *q <= 'f') {
            d = (unsigned)(*q - 'a') + 10;
        } else if (*q >= 'A' && *q <= 'F') {
            d = (unsigned)(*q - 'A') + 10;
        } else {
            return 0;
        }
        v = v * 16 + d;
    }
    *value = v;
    return 1;
}

/* Strict dotted quad: exactly four decimal groups 0-255 separated by
 * dots and nothing else after the last one. */
static int parse_ipv4(const char *p, unsigned char bytes[4]) {
    for (int i = 0; i < 4; i++) {
        int v = 0;
        int digits = 0;
        int leading_zero = 0;
        while (*p >= '0' && *p <= '9') {
            if (digits == 0 && *p == '0') {
                leading_zero = 1;
            }
            v = v * 10 + (*p - '0');
            digits++;
            if (digits > 3 || v > 255) {
                return 0;
            }
            p++;
        }
        /* Leading zeros are rejected like glibc: "01" is the classic
         * octal ambiguity, a strict parser must not accept it. */
        if (digits == 0 || (leading_zero && digits > 1)) {
            return 0;
        }
        bytes[i] = (unsigned char)v;
        if (i < 3) {
            if (*p != '.') {
                return 0;
            }
            p++;
        }
    }
    return *p == '\0';
}

/* One ':'-separated run of words. A dotted quad is only valid as the
 * last token of the whole address (allow_quad and p reaching end). */
static int parse_word_list(const char *p, const char *end, unsigned *words,
                           int *count, int allow_quad) {
    *count = 0;
    if (p == end) {
        /* An empty side is valid only as the empty half of "::". */
        return 1;
    }
    for (;;) {
        const char *tok = p;
        while (p < end && *p != ':') {
            p++;
        }
        if (p == tok) {
            return 0; /* empty token inside the run */
        }
        if (memchr(tok, '.', (size_t)(p - tok))) {
            if (!allow_quad || p != end) {
                return 0;
            }
            /* The quad writes two words at indices *count and
             * *count + 1: both must stay inside words[8]. */
            if (*count > 6) {
                return 0;
            }
            unsigned char bytes[4];
            if (!parse_ipv4(tok, bytes)) {
                return 0;
            }
            words[(*count)++] = ((unsigned)bytes[0] << 8) | bytes[1];
            words[(*count)++] = ((unsigned)bytes[2] << 8) | bytes[3];
            return *count <= 8;
        }
        /* Bounds check BEFORE the store: parse_hex_word writes through
         * &words[(*count)++], and a ninth token would land past the
         * end of an 8-word array. */
        if (*count == 8) {
            return 0;
        }
        if (!parse_hex_word(tok, p, &words[(*count)++])) {
            return 0;
        }
        if (p == end) {
            return 1;
        }
        p++; /* skip the separator; the next token must be non-empty */
        if (p == end) {
            return 0; /* trailing ':' */
        }
    }
}

static int inet_pton6(const char *src, unsigned char *dst) {
    unsigned left[8];
    unsigned right[8];
    unsigned words[8];
    int nleft = 0;
    int nright = 0;

    const char *dcolon = strstr(src, "::");
    if (dcolon && strstr(dcolon + 2, "::")) {
        return 0; /* more than one "::" */
    }
    if (!parse_word_list(src, dcolon ? dcolon : src + strlen(src),
                         left, &nleft, dcolon == 0)) {
        return 0;
    }
    if (dcolon) {
        if (!parse_word_list(dcolon + 2, src + strlen(src),
                             right, &nright, 1)) {
            return 0;
        }
        if (nleft + nright > 7) {
            return 0; /* "::" must stand for at least one zero word */
        }
    } else if (nleft != 8) {
        return 0;
    }

    int zeros = 8 - (nleft + nright);
    for (int i = 0; i < nleft; i++) {
        words[i] = left[i];
    }
    for (int i = 0; i < zeros; i++) {
        words[nleft + i] = 0;
    }
    for (int i = 0; i < nright; i++) {
        words[nleft + zeros + i] = right[i];
    }
    for (int i = 0; i < 8; i++) {
        dst[2 * i] = (unsigned char)(words[i] >> 8);
        dst[2 * i + 1] = (unsigned char)words[i];
    }
    return 1;
}

int inet_pton(int af, const char *src, void *dst) {
    if (af == AF_INET) {
        return parse_ipv4(src, dst) ? 1 : 0;
    }
    if (af == AF_INET6) {
        return inet_pton6(src, dst);
    }
    errno = EAFNOSUPPORT;
    return -1;
}

static const char hex_digits[] = "0123456789abcdef";

static void format_word(unsigned w, char **out) {
    char reversed[4];
    int n = 0;
    do {
        reversed[n++] = hex_digits[w % 16];
        w /= 16;
    } while (w);
    while (n) {
        *(*out)++ = reversed[--n];
    }
}

static const char *inet_ntop6(const unsigned char *src, char *dst,
                              socklen_t size) {
    unsigned words[8];
    for (int i = 0; i < 8; i++) {
        words[i] = ((unsigned)src[2 * i] << 8) | src[2 * i + 1];
    }
    /* Printing policy. RFC 5952 section 5 recommends the dotted-quad
     * tail for both v4-mapped and v4-compatible addresses, and glibc
     * prints both with a dotted tail when the zero run starts at word
     * 0. Our deliberate choice: only the v4-mapped range (::ffff:0:0/96
     * - five zero words followed by 0xffff) prints in dotted form
     * (::ffff:a.b.c.d; the zero address of the range, ::ffff:0:0, prints
     * as ::ffff:0.0.0.0); v4-compatible addresses
     * (::a.b.c.d) and everything else stay hexadecimal, like musl
     * prints. The divergence from glibc is limited to the
     * v4-compatible range. */
    if (words[0] == 0 && words[1] == 0 && words[2] == 0 &&
        words[3] == 0 && words[4] == 0 && words[5] == 0xffff) {
        char buf[INET6_ADDRSTRLEN];
        snprintf(buf, sizeof buf, "::ffff:%u.%u.%u.%u",
                 src[12], src[13], src[14], src[15]);
        size_t len = strlen(buf) + 1;
        if (len > size) {
            errno = ENOSPC;
            return 0;
        }
        memcpy(dst, buf, len);
        return dst;
    }
    /* The longest run of zero words compresses to "::", but only if it
     * spans at least two words (RFC 5952). */
    int best = -1;
    int best_len = 0;
    for (int i = 0; i < 8; i++) {
        if (words[i] != 0) {
            continue;
        }
        int j = i;
        while (j < 8 && words[j] == 0) {
            j++;
        }
        if (j - i > best_len) {
            best_len = j - i;
            best = i;
        }
        i = j;
    }
    if (best_len < 2) {
        best = -1;
    }

    char buf[INET6_ADDRSTRLEN];
    char *o = buf;
    int first = 1;
    int i = 0;
    while (i < 8) {
        if (best >= 0 && i == best) {
            *o++ = ':';
            *o++ = ':';
            i += best_len;
            first = 0;
            continue;
        }
        /* After a "::" the separator is already written; otherwise a
         * plain ':' separates the words. */
        if (!first && o[-1] != ':') {
            *o++ = ':';
        }
        format_word(words[i], &o);
        first = 0;
        i++;
    }
    *o = '\0';

    size_t len = (size_t)(o - buf) + 1;
    if (len > size) {
        errno = ENOSPC;
        return 0;
    }
    memcpy(dst, buf, len);
    return dst;
}

const char *inet_ntop(int af, const void *src, char *dst, socklen_t size) {
    if (af == AF_INET) {
        const unsigned char *a = src;
        char buf[INET_ADDRSTRLEN];
        snprintf(buf, sizeof buf, "%u.%u.%u.%u",
                 a[0], a[1], a[2], a[3]);
        size_t len = strlen(buf) + 1;
        if (len > size) {
            errno = ENOSPC;
            return 0;
        }
        memcpy(dst, buf, len);
        return dst;
    }
    if (af == AF_INET6) {
        return inet_ntop6(src, dst, size);
    }
    errno = EAFNOSUPPORT;
    return 0;
}
