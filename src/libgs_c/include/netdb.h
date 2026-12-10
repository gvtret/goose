#ifndef GS_NETDB_H
#define GS_NETDB_H

#include <sys/socket.h>

/* The EAI_* result codes: numeric values pinned from
 * /usr/include/netdb.h (host glibc, read 2026-12-07), per design 4.10
 * - the codes match glibc's numerics so applications can switch on
 * them unchanged. Negative by convention. */
#define EAI_BADFLAGS -1
#define EAI_NONAME -2
#define EAI_AGAIN -3
#define EAI_FAIL -4
#define EAI_NODATA -5
#define EAI_FAMILY -6
#define EAI_SOCKTYPE -7
#define EAI_SERVICE -8
#define EAI_ADDRFAMILY -9
#define EAI_MEMORY -10
#define EAI_SYSTEM -11
#define EAI_OVERFLOW -12

/* getaddrinfo hint flags: values pinned from /usr/include/netdb.h
 * (2026-12-07). AI_V4MAPPED is accepted and ignored; AI_ADDRCONFIG
 * filters families per design 4.1; the rest are unknown flags ->
 * EAI_BADFLAGS. */
#define AI_PASSIVE 0x0001
#define AI_CANONNAME 0x0002
#define AI_NUMERICHOST 0x0004
#define AI_V4MAPPED 0x0008
#define AI_ALL 0x0010
#define AI_ADDRCONFIG 0x0020
#define AI_NUMERICSERV 0x0400

/* getnameinfo flags: values pinned from /usr/include/netdb.h
 * (2026-12-07). NI_MAXHOST/NI_MAXSERV size the caller's buffers. */
#define NI_NUMERICHOST 1
#define NI_NUMERICSERV 2
#define NI_NOFQDN 4
#define NI_NAMEREQD 8
#define NI_DGRAM 16
#define NI_MAXHOST 1025
#define NI_MAXSERV 32

struct addrinfo {
    int ai_flags;
    int ai_family;
    int ai_socktype;
    int ai_protocol;
    socklen_t ai_addrlen;
    struct sockaddr *ai_addr;
    char *ai_canonname;
    struct addrinfo *ai_next;
};

int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res);
void freeaddrinfo(struct addrinfo *res);
int getnameinfo(const struct sockaddr *addr, socklen_t addrlen,
                char *host, socklen_t hostlen,
                char *serv, socklen_t servlen, int flags);

/* Pinned numerics (design 4.10): guard against accidental renumbering. */
_Static_assert(AI_PASSIVE == 0x0001, "AI_PASSIVE");
_Static_assert(AI_CANONNAME == 0x0002, "AI_CANONNAME");
_Static_assert(AI_NUMERICHOST == 0x0004, "AI_NUMERICHOST");
_Static_assert(AI_V4MAPPED == 0x0008, "AI_V4MAPPED");
_Static_assert(AI_ALL == 0x0010, "AI_ALL");
_Static_assert(AI_ADDRCONFIG == 0x0020, "AI_ADDRCONFIG");
_Static_assert(AI_NUMERICSERV == 0x0400, "AI_NUMERICSERV");
_Static_assert(NI_NUMERICHOST == 1, "NI_NUMERICHOST");
_Static_assert(NI_NUMERICSERV == 2, "NI_NUMERICSERV");
_Static_assert(NI_NOFQDN == 4, "NI_NOFQDN");
_Static_assert(NI_NAMEREQD == 8, "NI_NAMEREQD");
_Static_assert(NI_DGRAM == 16, "NI_DGRAM");

#endif
