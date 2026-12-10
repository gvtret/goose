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
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/uio.h>

/* Lazy WSAStartup once. */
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
        /* Record failure as started so we do not retry forever; errno
         * surfaces on the next call. */
        __atomic_store_n(&gs_wsa_started, 1, __ATOMIC_RELEASE);
    }
}


/* Map WSA code -> errno through the DOS table plus the WSA-specific
 * entries the table does not name. */
static int wsa_to_errno(int code) {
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
    if (level == SOL_SOCKET && opt == SO_TYPE) return 3; /* SO_TYPE */
    if (level == SOL_SOCKET && opt == SO_ERROR) return 4;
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
    struct sockaddr tmp;
    int *plen = addrlen ? &len : 0;
    SOCKET s = wsa_accept((SOCKET)h, addr ? &tmp : 0, plen);
    if (s == INVALID_SOCKET) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    /* translate family back */
    if (addr && addrlen) {
        memcpy(addr, &tmp, len < *addrlen ? len : *addrlen);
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
    struct sockaddr tmp;
    int rc = wsa_getsockname((SOCKET)h, &tmp, &len);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    if (addr) {
        memcpy(addr, &tmp, len < (int)*addrlen ? len : (int)*addrlen);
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
    struct sockaddr tmp;
    int rc = wsa_getpeername((SOCKET)h, &tmp, &len);
    if (rc != 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    if (addr) {
        memcpy(addr, &tmp, len < (int)*addrlen ? len : (int)*addrlen);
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
    struct sockaddr tmp;
    struct sockaddr *ap = addr ? &tmp : 0;
    int *plen = addr ? &alen : 0;
    int rc = wsa_recvfrom((SOCKET)h, buf, (int)len, flags, ap, plen);
    if (rc < 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    if (addr && addrlen) {
        memcpy(addr, &tmp, alen < (int)*addrlen ? alen : (int)*addrlen);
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
        wsa[i].events = fds[i].events;
        wsa[i].revents = 0;
    }
    int rc = wsa_poll(wsa, (unsigned long)nfds, timeout);
    if (rc < 0) { errno = wsa_to_errno(WSAGetLastError()); return -1; }
    for (nfds_t i = 0; i < nfds; i++) {
        fds[i].revents = wsa[i].revents;
    }
    return rc;
}

/* getaddrinfo/getnameinfo/freeaddrinfo via ws2_32. */
int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res) {
    gs_net_init_once();
    /* Winsock's getaddrinfo uses Windows addrinfo (same layout enough).
     * Call directly; family translation happens in the returned list. */
    struct addrinfo *r = NULL;
    int rc = wsa_getaddrinfo(node, service, hints, &r);
    if (rc != 0) {
        /* rc is a WSA EAI code; map to our EAI by negating? Winsock
         * returns positive WSA codes; our codes are negative. Winsock's
         * getaddrinfo returns 0 on success and a (positive) WSA error
         * on failure, whereas ours returns negative EAI. Translate the
         * common ones. */
        errno = 0;
        /* Map via a small table. */
        int eai = EAI_FAIL;
        switch (rc) {
        case 11001: eai = EAI_NONAME; break; /* WSAHOST_NOT_FOUND */
        case 11002: eai = EAI_AGAIN; break;  /* WSATRY_AGAIN */
        case 11003: eai = EAI_FAIL; break;   /* WSANO_RECOVERY */
        case 11004: eai = EAI_NONAME; break; /* WSANO_DATA */
        default: eai = EAI_FAIL; break;
        }
        return eai;
    }
    /* Translate family fields in the result list. */
    for (struct addrinfo *p = r; p; p = p->ai_next) {
        if (p->ai_family == AF_INET_W) p->ai_family = AF_INET;
        else if (p->ai_family == AF_INET6_W) p->ai_family = AF_INET6;
        if (p->ai_addr) {
            if (p->ai_addr->sa_family == AF_INET_W) p->ai_addr->sa_family = AF_INET;
            else if (p->ai_addr->sa_family == AF_INET6_W) p->ai_addr->sa_family = AF_INET6;
        }
    }
    if (res) *res = r;
    return 0;
}

void freeaddrinfo(struct addrinfo *res) {
    wsa_freeaddrinfo(res);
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
                             host, hl, serv, sl, flags);
    if (rc != 0) {
        /* map WSA error -> EAI */
        return EAI_FAIL;
    }
    return 0;
}

/* inet_pton/inet_ntop: pure userspace conversions (see os/windows/inet.c). */
