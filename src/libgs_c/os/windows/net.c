/* The socket layer of the x86_64-windows target (design S8 4.8-4.12).
 * All calls go through ws2_32.dll; the public POSIX surfaces and
 * constants are translated at the boundary. WSAStartup runs once,
 * lazily, before the first socket call. closesocket (not close) is
 * used on the socket kind; WSAGetLastError is mapped to errno through
 * the same table as GetLastError. */
#include <win/win_base.h>
#include <win/win_sock.h>
#include <win/win_conv.h>

#include "errors.h"
#include "internal.h"

#include <errno.h>
#include <netinet/in.h>
#include <netdb.h>
#include <poll.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/uio.h>

/* Lazy WSAStartup once. */
int wsa_to_errno(int code);
typedef unsigned char BYTE;
#define MAKEWORD(a, b) ((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))
static volatile int gs_wsa_started;
static void gs_net_init_once(void) {
    if (__atomic_load_n(&gs_wsa_started, __ATOMIC_ACQUIRE)) {
        return;
    }
    WSADATA data;
    memset(&data, 0, sizeof data);
    int rc = WSAStartup(MAKEWORD(2, 2), &data);
    /* Never clean up: the process owns WSA for its lifetime. */
    if (rc == 0) {
        __atomic_store_n(&gs_wsa_started, 1, __ATOMIC_RELEASE);
    } else {
        /* Leave started unset so the next call retries; surface the
         * error through errno. */
        errno = wsa_to_errno(rc);
    }
}


/* Map WSA code -> errno through the DOS table plus the WSA-specific
 * entries the table does not name. */
int wsa_to_errno(int code) {
    switch (code) {
    case WSAEWOULDBLOCK:
        return EAGAIN;
    case WSAEINPROGRESS:
    case WSAEALREADY:
        return EINPROGRESS;
    case WSAEINTR:
        return EINTR;
    case WSAEBADF:
    case WSAENOTSOCK:
        return EBADF;
    case WSAEACCES:
        return EACCES;
    case WSAEFAULT:
        return EFAULT;
    case WSAEINVAL:
        return EINVAL;
    case WSAEMFILE:
        return EMFILE;
    case WSAEADDRINUSE:
        return EADDRINUSE;
    case WSAEADDRNOTAVAIL:
        return EADDRNOTAVAIL;
    case WSAENETDOWN:
    case WSAENETUNREACH:
        return ENETUNREACH;
    case WSAENOBUFS:
        return ENOBUFS;
    case WSAEISCONN:
        return EISCONN;
    case WSAENOTCONN:
        return ENOTCONN;
    case WSAECONNREFUSED:
        return ECONNREFUSED;
    case WSAECONNRESET:
        return ECONNRESET;
    case WSAESHUTDOWN:
        return ESHUTDOWN;
    case WSAENETRESET:
        return ENETRESET;
    case WSAECONNABORTED:
        return ECONNABORTED;
    case WSAEHOSTUNREACH:
        return EHOSTUNREACH;
    case WSAETIMEDOUT:
        return ETIMEDOUT;
    case WSAEAFNOSUPPORT:
        return EAFNOSUPPORT;
    default:
        return gs_win_error_to_errno((DWORD)code);
    }
}

/* Translate public (Linux) address family -> Windows. */
static int fam_to_win(int f) {
    if (f == AF_INET) return AF_INET_W;
    if (f == AF_INET6) return AF_INET6_W;
    return f;
}

/* Translate public socket type -> windows (same numerics for stream/dgram). */
/* Protocol from socktype when 0. */
static int proto_from_type(int type) {
    if (type == SOCK_STREAM) return IPPROTO_TCP;
    if (type == SOCK_DGRAM) return IPPROTO_UDP;
    return 0;
}

/* Translate public SOL_SOCKET/SO_* -> windows values.
 * Windows SOL_SOCKET == 0xffff, SO_* differ. We only need SO_REUSEADDR
 * round-trip; map it. */
#define SOL_SOCKET_W 0xffff
#define SO_REUSEADDR_W 4

static int level_to_win(int level) {
    if (level == SOL_SOCKET) return SOL_SOCKET_W;
    return level;
}
static int optname_to_win(int level, int opt) {
    if (level == SOL_SOCKET && opt == SO_REUSEADDR) return SO_REUSEADDR_W;
    if (level == SOL_SOCKET && opt == SO_TYPE) return 0x1008;
    if (level == SOL_SOCKET && opt == SO_ERROR) return 0x1007;
    return opt;
}

static int domain_to_win(int d) { return fam_to_win(d); }

/* ---- public API ---- */

int socket(int domain, int type, int protocol) {
    gs_net_init_once();
    int p = protocol;
    if (p == 0 && (type & 0xff) != 0) {
        p = proto_from_type(type & 0xff);
    }
    /* strip SOCK_NONBLOCK/CLOEXEC bits? public type may include flags on linux;
     * keep simple. */
    SOCKET s = wsa_socket(domain_to_win(domain), type, p, 0, 0, 0);
    if (s == INVALID_SOCKET) {
        errno = wsa_to_errno(WSAGetLastError());
        return -1;
    }
    int fd = gs_win_fd_alloc((HANDLE)s, GS_WIN_FD_SOCKET, 0);
    if (fd < 0) {
        wsa_closesocket(s);
        errno = ENOMEM;
        return -1;
    }
    return fd;
}

int bind(int fd, const struct sockaddr *addr, socklen_t addrlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) {
        errno = EBADF; return -1;
    }
    /* Translate sockaddr family in place is risky; build a temp copy for v4/v6. */
    /* For AF_INET/AF_INET6 the family numeric differs (AF_INET6 10 vs 23).
     * Need to translate the family field in the address. */
    char buf[28];
    if (addrlen > sizeof buf) { errno = EINVAL; return -1; }
    memcpy(buf, addr, addrlen);
    if (addr->sa_family == AF_INET) ((struct sockaddr_in *)buf)->sin_family = AF_INET_W;
    else if (addr->sa_family == AF_INET6) ((struct sockaddr_in6 *)buf)->sin6_family = AF_INET6_W;
    int rc = wsa_bind((SOCKET)h, (const struct sockaddr *)buf, (int)addrlen);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return 0;
}

int listen(int fd, int backlog) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int rc = wsa_listen((SOCKET)h, backlog);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return 0;
}

int accept(int fd, struct sockaddr *addr, socklen_t *addrlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int len = addrlen ? (int)*addrlen : 0;
    char tmp[28];
    int *plen = addrlen ? &len : 0;
    SOCKET s = wsa_accept((SOCKET)h, addr ? (struct sockaddr *)tmp : 0, plen);
    if (s == INVALID_SOCKET) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    /* translate family back */
    if (addr && addrlen) {
        size_t n = len < (int)*addrlen ? (size_t)len : (size_t)*addrlen;
        if (n > sizeof tmp) n = sizeof tmp;
        memcpy(addr, tmp, n);
        if (addr->sa_family == AF_INET_W) addr->sa_family = AF_INET;
        else if (addr->sa_family == AF_INET6_W) addr->sa_family = AF_INET6;
        *addrlen = (socklen_t)len;
    }
    int nfd = gs_win_fd_alloc((HANDLE)s, GS_WIN_FD_SOCKET, 0);
    if (nfd < 0) { wsa_closesocket(s); errno = ENOMEM; return -1; }
    return nfd;
}

int connect(int fd, const struct sockaddr *addr, socklen_t addrlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    char buf[28];
    if (addrlen > sizeof buf) { errno = EINVAL; return -1; }
    memcpy(buf, addr, addrlen);
    if (addr->sa_family == AF_INET) ((struct sockaddr_in *)buf)->sin_family = AF_INET_W;
    else if (addr->sa_family == AF_INET6) ((struct sockaddr_in6 *)buf)->sin6_family = AF_INET6_W;
    int rc = wsa_connect((SOCKET)h, (const struct sockaddr *)buf, (int)addrlen, 0, 0, 0, 0);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return 0;
}

int shutdown(int fd, int how) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int rc = wsa_shutdown((SOCKET)h, how);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return 0;
}

int getsockname(int fd, struct sockaddr *addr, socklen_t *addrlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int len = addrlen ? (int)*addrlen : 0;
    char tmp[28];
    int rc = wsa_getsockname((SOCKET)h, (struct sockaddr *)tmp, &len);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    if (addr) {
        size_t n = len < (int)*addrlen ? (size_t)len : (size_t)*addrlen;
        if (n > sizeof tmp) n = sizeof tmp;
        memcpy(addr, tmp, n);
        if (addr->sa_family == AF_INET_W) addr->sa_family = AF_INET;
        else if (addr->sa_family == AF_INET6_W) addr->sa_family = AF_INET6;
    }
    if (addrlen) *addrlen = (socklen_t)len;
    return 0;
}

int getpeername(int fd, struct sockaddr *addr, socklen_t *addrlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int len = addrlen ? (int)*addrlen : 0;
    char tmp[28];
    int rc = wsa_getpeername((SOCKET)h, (struct sockaddr *)tmp, &len);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    if (addr) {
        size_t n = len < (int)*addrlen ? (size_t)len : (size_t)*addrlen;
        if (n > sizeof tmp) n = sizeof tmp;
        memcpy(addr, tmp, n);
        if (addr->sa_family == AF_INET_W) addr->sa_family = AF_INET;
        else if (addr->sa_family == AF_INET6_W) addr->sa_family = AF_INET6;
    }
    if (addrlen) *addrlen = (socklen_t)len;
    return 0;
}

int setsockopt(int fd, int level, int optname, const void *optval, socklen_t optlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int wlevel = level_to_win(level);
    int wopt = optname_to_win(level, optname);
    int rc = wsa_setsockopt((SOCKET)h, wlevel, wopt, optval, (int)optlen);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return 0;
}

int getsockopt(int fd, int level, int optname, void *optval, socklen_t *optlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int wlevel = level_to_win(level);
    int wopt = optname_to_win(level, optname);
    int len = optlen ? (int)*optlen : 0;
    int rc = wsa_getsockopt((SOCKET)h, wlevel, wopt, optval, &len);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    if (optlen) *optlen = (socklen_t)len;
    return 0;
}

ssize_t send(int fd, const void *buf, size_t len, int flags) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    /* ignore MSG_NOSIGNAL/MSG_DONTWAIT (no SIGPIPE on windows). */
    int rc = wsa_send((SOCKET)h, buf, (int)len, flags & ~MSG_NOSIGNAL & ~MSG_DONTWAIT);
    if (rc < 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return (ssize_t)rc;
}

ssize_t recv(int fd, void *buf, size_t len, int flags) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int rc = wsa_recv((SOCKET)h, buf, (int)len, flags);
    if (rc < 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return (ssize_t)rc;
}

ssize_t sendto(int fd, const void *buf, size_t len, int flags,
               const struct sockaddr *addr, socklen_t addrlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    char abuf[28];
    const struct sockaddr *ap = addr;
    if (addr) {
        if (addrlen > sizeof abuf) { errno = EINVAL; return -1; }
        memcpy(abuf, addr, addrlen);
        if (addr->sa_family == AF_INET) ((struct sockaddr_in *)abuf)->sin_family = AF_INET_W;
        else if (addr->sa_family == AF_INET6) ((struct sockaddr_in6 *)abuf)->sin6_family = AF_INET6_W;
        ap = (const struct sockaddr *)abuf;
    }
    int rc = wsa_sendto((SOCKET)h, buf, (int)len, flags & ~MSG_NOSIGNAL, ap, (int)addrlen);
    if (rc < 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    return (ssize_t)rc;
}

ssize_t recvfrom(int fd, void *buf, size_t len, int flags,
                 struct sockaddr *addr, socklen_t *addrlen) {
    gs_net_init_once();
    HANDLE h; int kind;
    if (gs_win_fd_get(fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) { errno = EBADF; return -1; }
    int alen = addrlen ? (int)*addrlen : 0;
    char tmp[28];
    struct sockaddr *ap = addr ? (struct sockaddr *)tmp : 0;
    int *plen = addr ? &alen : 0;
    int rc = wsa_recvfrom((SOCKET)h, buf, (int)len, flags, ap, plen);
    if (rc < 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    if (addr && addrlen) {
        size_t n = alen < (int)*addrlen ? (size_t)alen : (size_t)*addrlen;
        if (n > sizeof tmp) n = sizeof tmp;
        memcpy(addr, tmp, n);
        if (addr->sa_family == AF_INET_W) addr->sa_family = AF_INET;
        else if (addr->sa_family == AF_INET6_W) addr->sa_family = AF_INET6;
        *addrlen = (socklen_t)alen;
    }
    return (ssize_t)rc;
}

ssize_t sendmsg(int fd, const struct msghdr *msg, int flags) {
    /* Thin wrapper over sendto for the single iovec case. */
    if (!msg || msg->msg_iovlen != 1) {
        errno = EINVAL; return -1;
    }
    return sendto(fd, msg->msg_iov[0].iov_base, msg->msg_iov[0].iov_len,
                  flags, (const struct sockaddr *)msg->msg_name,
                  msg->msg_namelen);
}

ssize_t recvmsg(int fd, struct msghdr *msg, int flags) {
    if (!msg || msg->msg_iovlen != 1) {
        errno = EINVAL; return -1;
    }
    socklen_t nlen = msg->msg_namelen;
    ssize_t r = recvfrom(fd, msg->msg_iov[0].iov_base, msg->msg_iov[0].iov_len,
                         flags, (struct sockaddr *)msg->msg_name, &nlen);
    if (r >= 0) {
        msg->msg_namelen = (int)nlen;
        msg->msg_flags = 0;
    }
    return r;
}

int poll(struct pollfd *fds, nfds_t nfds, int timeout) {
    gs_net_init_once();
    /* WSAPoll covers sockets only. Build a parallel WSAPOLLFDFD array. */
    WSAPOLLFDFD wsa[64];
    if (nfds > 64) { errno = EINVAL; return -1; }
    for (nfds_t i = 0; i < nfds; i++) {
        HANDLE h; int kind;
        if (gs_win_fd_get(fds[i].fd, &h, &kind, 0) || kind != GS_WIN_FD_SOCKET) {
            errno = EINVAL; return -1; /* files not pollable on windows */
        }
        wsa[i].fd = (SOCKET)h;
        /* translate Linux poll constants to Windows WSAPoll constants */
        wsa[i].events = 0;
        if (fds[i].events & POLLIN) wsa[i].events |= 0x0300;
        if (fds[i].events & POLLOUT) wsa[i].events |= 0x0010;
        if (fds[i].events & POLLERR) wsa[i].events |= 0x0001;
        if (fds[i].events & POLLHUP) wsa[i].events |= 0x0002;
        if (fds[i].events & POLLNVAL) wsa[i].events |= 0x0004;
        wsa[i].revents = 0;
    }
    int rc = wsa_poll(wsa, (unsigned long)nfds, timeout);
    if (rc < 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    for (nfds_t i = 0; i < nfds; i++) {
        short rv = 0;
        if (wsa[i].revents & 0x0300) rv |= POLLIN;
        if (wsa[i].revents & 0x0010) rv |= POLLOUT;
        if (wsa[i].revents & 0x0001) rv |= POLLERR;
        if (wsa[i].revents & 0x0002) rv |= POLLHUP;
        if (wsa[i].revents & 0x0004) rv |= POLLNVAL;
        fds[i].revents = rv;
    }
    return rc;
}

/* getaddrinfo/getnameinfo/freeaddrinfo via ws2_32. */
static int ai_flags_to_win(int flags) {
    int w = flags & (AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST);
    if (flags & AI_V4MAPPED) w |= 0x0800;
    if (flags & AI_ALL) w |= 0x0100;
    if (flags & AI_ADDRCONFIG) w |= 0x0400;
    if (flags & AI_NUMERICSERV) w |= 0x0008;
    return w;
}
static int ai_family_to_win(int f) {
    if (f == AF_INET) return AF_INET_W;
    if (f == AF_INET6) return AF_INET6_W;
    return f;
}
static int ai_family_from_win(int f) {
    if (f == AF_INET_W) return AF_INET;
    if (f == AF_INET6_W) return AF_INET6;
    return f;
}

int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res) {
    gs_net_init_once();
    WS2_ADDRINFO whints;
    memset(&whints, 0, sizeof whints);
    if (hints) {
        whints.ai_flags = ai_flags_to_win(hints->ai_flags);
        whints.ai_family = ai_family_to_win(hints->ai_family);
        whints.ai_socktype = hints->ai_socktype;
        whints.ai_protocol = hints->ai_protocol;
    }
    WS2_ADDRINFO *wr = NULL;
    int rc = wsa_getaddrinfo(node, service, hints ? &whints : 0, &wr);
    if (rc != 0) {
        int eai = EAI_FAIL;
        switch (rc) {
        case 11001: eai = EAI_NONAME; break;
        case 11002: eai = EAI_AGAIN; break;
        case 11003: eai = EAI_FAIL; break;
        case 11004: eai = EAI_NONAME; break;
        case 10108: eai = EAI_SERVICE; break;
        case 10109: eai = EAI_SERVICE; break;
        default: eai = EAI_FAIL; break;
        }
        return eai;
    }
    struct addrinfo *head = NULL, **tail = &head;
    for (WS2_ADDRINFO *p = wr; p; p = p->ai_next) {
        struct addrinfo *n = malloc(sizeof *n);
        if (!n) {
            for (struct addrinfo *q = head; q;) {
                struct addrinfo *nx = q->ai_next;
                free(q->ai_addr);
                free(q->ai_canonname);
                free(q);
                q = nx;
            }
            wsa_freeaddrinfo(wr);
            return EAI_MEMORY;
        }
        memset(n, 0, sizeof *n);
        n->ai_flags = p->ai_flags;
        n->ai_family = ai_family_from_win(p->ai_family);
        n->ai_socktype = p->ai_socktype;
        n->ai_protocol = p->ai_protocol;
        n->ai_addrlen = (socklen_t)p->ai_addrlen;
        if (p->ai_addrlen > 0) {
            n->ai_addr = malloc(p->ai_addrlen);
            if (n->ai_addr) {
                memcpy(n->ai_addr, p->ai_addr, p->ai_addrlen);
                if (n->ai_addr->sa_family == AF_INET_W) n->ai_addr->sa_family = AF_INET;
                else if (n->ai_addr->sa_family == AF_INET6_W) n->ai_addr->sa_family = AF_INET6;
            }
        }
        if (p->ai_canonname) {
            size_t l = strlen(p->ai_canonname) + 1;
            n->ai_canonname = malloc(l);
            if (n->ai_canonname) memcpy(n->ai_canonname, p->ai_canonname, l);
        }
        n->ai_next = NULL;
        *tail = n;
        tail = &n->ai_next;
    }
    wsa_freeaddrinfo(wr);
    if (res) *res = head;
    return 0;
}

void freeaddrinfo(struct addrinfo *res) {
    while (res) {
        struct addrinfo *nx = res->ai_next;
        free(res->ai_addr);
        free(res->ai_canonname);
        free(res);
        res = nx;
    }
}

static int ni_flags_to_win(int flags) {
    int w = 0;
    if (flags & NI_NUMERICHOST) w |= 0x0002;
    if (flags & NI_NUMERICSERV) w |= 0x0008;
    if (flags & NI_NOFQDN) w |= 0x0001;
    if (flags & NI_NAMEREQD) w |= 0x0004;
    if (flags & NI_DGRAM) w |= 0x0010;
    return w;
}

int getnameinfo(const struct sockaddr *addr, socklen_t addrlen,
                char *host, socklen_t hostlen,
                char *serv, socklen_t servlen, int flags) {
    gs_net_init_once();
    if (!addr) return EAI_FAMILY;
    if (addrlen < sizeof(sa_family_t)) return EAI_FAMILY;
    char buf[28];
    if (addrlen > sizeof buf) return EAI_FAMILY;
    memcpy(buf, addr, addrlen);
    if (addr->sa_family == AF_INET) ((struct sockaddr_in *)buf)->sin_family = AF_INET_W;
    else if (addr->sa_family == AF_INET6) ((struct sockaddr_in6 *)buf)->sin6_family = AF_INET6_W;
    else return EAI_FAMILY;
    DWORD hl = host ? (DWORD)hostlen : 0;
    DWORD sl = serv ? (DWORD)servlen : 0;
    int rc = wsa_getnameinfo((const struct sockaddr *)buf, (int)addrlen,
                              host, hl, serv, sl, ni_flags_to_win(flags));
    if (rc != 0) {
        int eai = EAI_FAIL;
        switch (rc) {
        case 11001: eai = EAI_NONAME; break;
        case 11002: eai = EAI_AGAIN; break;
        case 11003: eai = EAI_FAIL; break;
        case 11004: eai = EAI_NONAME; break;
        default: eai = EAI_FAIL; break;
        }
        return eai;
    }
    return 0;
}

/* inet_pton/inet_ntop: pure userspace conversions (see os/windows/inet.c). */
