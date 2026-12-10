/* Winsock2 surface used by the x86_64-windows socket layer (design
 * S8 4.8-4.12). Only ws2_32.dll imports. Every prototype here is
 * ours - no mingw headers. The C names are aliased to the real
 * ws2_32 export names via __asm__ labels, so they never collide with
 * our public POSIX wrappers in os/windows/net.c. */
#ifndef GS_WIN_SOCK_H
#define GS_WIN_SOCK_H

#include <win/win_base.h>
#include <sys/socket.h>  /* sockaddr, socklen_t, msghdr, iovec */

typedef struct {
    WORD wVersion;
    WORD wHighVersion;
    unsigned short iMaxSockets;
    unsigned short iMaxUdpDg;
    char *lpVendorInfo;
    char szDescription[257];
    char szSystemStatus[129];
} WSADATA;

#define WSAEINTR 10004
#define WSAEBADF 10009
#define WSAEACCES 10013
#define WSAEFAULT 10014
#define WSAEINVAL 10022
#define WSAEMFILE 10024
#define WSAEWOULDBLOCK 10035
#define WSAEINPROGRESS 10036
#define WSAEALREADY 10037
#define WSAENOTSOCK 10038
#define WSAEDESTADDRREQ 10039
#define WSAEMSGSIZE 10040
#define WSAEPROTOTYPE 10041
#define WSAENOPROTOOPT 10042
#define WSAEPROTONOSUPPORT 10043
#define WSAESOCKTNOSUPPORT 10044
#define WSAEOPNOTSUPP 10045
#define WSAEPFNOSUPPORT 10046
#define WSAEAFNOSUPPORT 10047
#define WSAEADDRINUSE 10048
#define WSAEADDRNOTAVAIL 10049
#define WSAENETDOWN 10050
#define WSAENETUNREACH 10051
#define WSAENETRESET 10052
#define WSAECONNABORTED 10053
#define WSAECONNRESET 10054
#define WSAENOBUFS 10055
#define WSAEISCONN 10056
#define WSAENOTCONN 10057
#define WSAESHUTDOWN 10058
#define WSAETIMEDOUT 10060
#define WSAECONNREFUSED 10061
#define WSAEHOSTUNREACH 10065
#define WSAEPROVIDERFAILEDINIT 10106
#define WSANOTINITIALISED 10093

#define AF_INET_W 2
#define AF_INET6_W 23

typedef size_t SOCKET;
#define INVALID_SOCKET ((SOCKET)~0)

/* WSAPoll fd (same layout as our pollfd). */
typedef struct {
    SOCKET fd;
    short events;
    short revents;
} WSAPOLLFDFD;

int WINAPI WSAStartup(WORD version, WSADATA *data) __asm__("WSAStartup");
int WINAPI WSACleanup(void) __asm__("WSACleanup");
int WINAPI WSAGetLastError(void) __asm__("WSAGetLastError");
SOCKET WINAPI wsa_closesocket(SOCKET s) __asm__("closesocket");
int wsa_to_errno(int code);

SOCKET WINAPI wsa_socket(int af, int type, int protocol, void *ei,
                          unsigned group, DWORD flags) __asm__("socket");
int WINAPI wsa_bind(SOCKET s, const struct sockaddr *name, int namelen) __asm__("bind");
int WINAPI wsa_listen(SOCKET s, int backlog) __asm__("listen");
SOCKET WINAPI wsa_accept(SOCKET s, struct sockaddr *addr, int *addrlen) __asm__("accept");
int WINAPI wsa_connect(SOCKET s, const struct sockaddr *name, int namelen,
                       void *caller, void *callee, void *sqos,
                       void *gqos) __asm__("connect");
int WINAPI wsa_shutdown(SOCKET s, int how) __asm__("shutdown");
int WINAPI wsa_getsockname(SOCKET s, struct sockaddr *name, int *namelen) __asm__("getsockname");
int WINAPI wsa_getpeername(SOCKET s, struct sockaddr *name, int *namelen) __asm__("getpeername");
int WINAPI wsa_setsockopt(SOCKET s, int level, int optname,
                          const void *optval, int optlen) __asm__("setsockopt");
int WINAPI wsa_getsockopt(SOCKET s, int level, int optname,
                          void *optval, int *optlen) __asm__("getsockopt");
int WINAPI wsa_send(SOCKET s, const void *buf, int len, int flags) __asm__("send");
int WINAPI wsa_recv(SOCKET s, void *buf, int len, int flags) __asm__("recv");
int WINAPI wsa_sendto(SOCKET s, const void *buf, int len, int flags,
                      const struct sockaddr *to, int tolen) __asm__("sendto");
int WINAPI wsa_recvfrom(SOCKET s, void *buf, int len, int flags,
                        struct sockaddr *from, int *fromlen) __asm__("recvfrom");
int WINAPI wsa_poll(WSAPOLLFDFD *fds, unsigned long nfds, int timeout) __asm__("WSAPoll");

/* getaddrinfo/getnameinfo via ws2_32. */
/* Winsock's ADDRINFO layout differs from our public struct addrinfo
 * (size_t ai_addrlen, canonname before ai_addr): rebuilt field-by-field. */
typedef struct gs_ws2_addrinfo {
    int ai_flags;
    int ai_family;
    int ai_socktype;
    int ai_protocol;
    size_t ai_addrlen;
    char *ai_canonname;
    struct sockaddr *ai_addr;
    struct gs_ws2_addrinfo *ai_next;
} WS2_ADDRINFO;

int WINAPI wsa_getaddrinfo(const char *node, const char *service,
                           const WS2_ADDRINFO *hints,
                           WS2_ADDRINFO **res) __asm__("getaddrinfo");
void WINAPI wsa_freeaddrinfo(WS2_ADDRINFO *res) __asm__("freeaddrinfo");
int WINAPI wsa_getnameinfo(const struct sockaddr *sa, socklen_t salen,
                           char *host, DWORD hostlen, char *serv,
                           DWORD servlen, int flags) __asm__("getnameinfo");

#endif
