#ifndef GS_NETINET_IN_H
#define GS_NETINET_IN_H

#include <stddef.h>
#include <sys/socket.h>
#include <sys/types.h>

typedef unsigned short in_port_t;
typedef unsigned int in_addr_t;

/* Byte-order helpers: both Linux targets are little-endian, so the
 * network order needs a byte swap; the builtins fold to one shift
 * instruction and constant-fold for literals. */
#define htons(x) __builtin_bswap16(x)
#define htonl(x) __builtin_bswap32(x)
#define ntohs(x) __builtin_bswap16(x)
#define ntohl(x) __builtin_bswap32(x)

/* IP protocols (kernel values). */
#define IPPROTO_IP 0
#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_IPV6 41
#define IPPROTO_ICMPV6 58

/* IPv4 addresses (host byte order). */
#define INADDR_ANY 0x00000000u
#define INADDR_LOOPBACK 0x7f000001u
#define INADDR_BROADCAST 0xffffffffu
#define INADDR_NONE 0xffffffffu

/* Buffer sizes inet_ntop needs for the dotted and the text forms. */
#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46

struct in_addr {
    in_addr_t s_addr;
};

/* Self-defined: linux/in6.h is not included on purpose - it defines
 * the s6_addr macro at file level, which would collide with member
 * names (Task 1 finding). */
struct in6_addr {
    unsigned char s6_addr[16];
};

/* Kernel-compatible sockaddr_in: 16 bytes, port at offset 2 (network
 * byte order), address at offset 4. */
struct sockaddr_in {
    sa_family_t sin_family;
    in_port_t sin_port;
    struct in_addr sin_addr;
    unsigned char sin_zero[8];
};

/* Kernel-compatible sockaddr_in6: 28 bytes, flowinfo at 4, address at
 * 8, scope id at 24. */
struct sockaddr_in6 {
    sa_family_t sin6_family;
    in_port_t sin6_port;
    unsigned int sin6_flowinfo;
    struct in6_addr sin6_addr;
    unsigned int sin6_scope_id;
};

_Static_assert(sizeof(struct sockaddr_in) == 16,
               "struct sockaddr_in must match the kernel layout");
_Static_assert(offsetof(struct sockaddr_in, sin_port) == 2,
               "sockaddr_in sin_port offset must match the kernel layout");
_Static_assert(offsetof(struct sockaddr_in, sin_addr) == 4,
               "sockaddr_in sin_addr offset must match the kernel layout");
_Static_assert(sizeof(struct sockaddr_in6) == 28,
               "struct sockaddr_in6 must match the kernel layout");
_Static_assert(offsetof(struct sockaddr_in6, sin6_flowinfo) == 4,
               "sockaddr_in6 sin6_flowinfo offset must match the kernel "
               "layout");
_Static_assert(offsetof(struct sockaddr_in6, sin6_addr) == 8,
               "sockaddr_in6 sin6_addr offset must match the kernel layout");
_Static_assert(offsetof(struct sockaddr_in6, sin6_scope_id) == 24,
               "sockaddr_in6 sin6_scope_id offset must match the kernel "
               "layout");

int inet_pton(int af, const char *src, void *dst);
const char *inet_ntop(int af, const void *src, char *dst, socklen_t size);

#endif
