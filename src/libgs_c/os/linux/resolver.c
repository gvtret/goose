#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Bounded sizes: every buffer and every loop below has a fixed ceiling,
 * a malformed hosts file or DNS answer can never grow memory or spin
 * (design 6, "Zhestkiy parser, limity razmera"). */
#define GS_RESOLVER_LINE_MAX 4096
#define GS_RESOLVER_MAX_SERVERS 3
#define GS_RESOLVER_MAX_RESULTS 16
#define GS_RESOLVER_DNS_TIMEOUT 1000
#define GS_RESOLVER_DNS_ATTEMPTS 2
#define GS_RESOLVER_CNAME_LIMIT 8
#define GS_RESOLVER_DNS_BUF 4096
#define GS_RESOLVER_NAME_MAX 256

static int name_eq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (unsigned char)(ca + 32);
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (unsigned char)(cb + 32);
        }
        if (ca != cb) {
            return 0;
        }
    }
    return *a == '\0' && *b == '\0';
}

/* AI_ADDRCONFIG probe (design 4.1): a UDP socket connected to the
 * family's loopback address. Success keeps the family; ENETUNREACH or
 * EADDRNOTAVAIL drops it; any other failure is not a drop signal. */
static int addrconfig(int family) {
    int fd = socket(family, SOCK_DGRAM, 0);
    if (fd < 0) {
        /* ENETUNREACH/EADDRNOTAVAIL means the family is unavailable;
         * anything else (e.g. EMFILE) is a real error -> EAI_SYSTEM. */
        if (errno == ENETUNREACH || errno == EADDRNOTAVAIL) {
            return 0;
        }
        errno = errno ? errno : ENOMEM;
        return -1;
    }
    int r;
    if (family == AF_INET) {
        struct sockaddr_in sin;
        memset(&sin, 0, sizeof sin);
        sin.sin_family = AF_INET;
        sin.sin_port = htons(0);
        sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        r = connect(fd, (struct sockaddr *)&sin, sizeof sin);
    } else {
        struct sockaddr_in6 sin6;
        memset(&sin6, 0, sizeof sin6);
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = htons(0);
        inet_pton(AF_INET6, "::1", &sin6.sin6_addr);
        r = connect(fd, (struct sockaddr *)&sin6, sizeof sin6);
    }
    int ok = r == 0;
    if (!ok && errno != ENETUNREACH && errno != EADDRNOTAVAIL) {
        ok = 1;
    }
    close(fd);
    return ok;
}

static void free_list(struct addrinfo *head) {
    while (head) {
        struct addrinfo *next = head->ai_next;
        free(head->ai_addr);
        free(head->ai_canonname);
        free(head);
        head = next;
    }
}

/* One result node; the sockaddr is malloc'ated with the family's exact
 * size and the port is stored in network byte order. */
static struct addrinfo *make_entry(int family, const unsigned char *addr,
                                   int socktype, int protocol,
                                   unsigned port, const char *canon) {
    struct addrinfo *e = (struct addrinfo *)malloc(sizeof *e);
    if (!e) {
        return NULL;
    }
    memset(e, 0, sizeof *e);
    size_t salen = (family == AF_INET) ? sizeof(struct sockaddr_in)
                                       : sizeof(struct sockaddr_in6);
    e->ai_family = family;
    e->ai_socktype = socktype;
    e->ai_protocol = protocol;
    e->ai_addrlen = (socklen_t)salen;
    e->ai_addr = (struct sockaddr *)malloc(salen);
    if (!e->ai_addr) {
        free(e);
        return NULL;
    }
    memset(e->ai_addr, 0, salen);
    if (family == AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)e->ai_addr;
        sin->sin_family = AF_INET;
        sin->sin_port = htons((in_port_t)port);
        sin->sin_addr.s_addr = htonl(((unsigned)addr[0] << 24) |
                                     ((unsigned)addr[1] << 16) |
                                     ((unsigned)addr[2] << 8) |
                                     (unsigned)addr[3]);
    } else {
        struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)e->ai_addr;
        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons((in_port_t)port);
        memcpy(sin6->sin6_addr.s6_addr, addr, 16);
    }
    if (canon) {
        size_t cl = strlen(canon);
        e->ai_canonname = (char *)malloc(cl + 1);
        if (!e->ai_canonname) {
            free(e->ai_addr);
            free(e);
            return NULL;
        }
        memcpy(e->ai_canonname, canon, cl + 1);
    }
    return e;
}

/* ---- hosts file stage ---- */

/* Streams the file line by line with a bounded buffer; a line longer
 * than the buffer is truncated and its rest discarded. Returns 0 only
 * on a read error; a missing file means "no entries", not an error. */
static int parse_hosts(const char *path, const char *node,
                       int *have_v4, int *have_v6,
                       unsigned char v4_addr[4], unsigned char v6_addr[16],
                       char *canon, size_t canon_sz, int *found) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return 1;
    }
    char line[GS_RESOLVER_LINE_MAX];
    int eof = 0;
    char c;
    while (!eof) {
        size_t n = 0;
        for (;;) {
            ssize_t r = read(fd, &c, 1);
            if (r == 0) {
                eof = 1;
                break;
            }
            if (r < 0) {
                close(fd);
                return 0;
            }
            if (c == '\n') {
                break;
            }
            if (n < sizeof line - 1) {
                line[n++] = c;
            }
        }
        line[n] = '\0';
        char *hash = strchr(line, '#');
        if (hash) {
            *hash = '\0';
        }
        char *toks[64];
        int ntok = 0;
        char *p = line;
        while (*p && ntok < 64) {
            while (*p == ' ' || *p == '\t' || *p == '\r') {
                p++;
            }
            if (!*p) {
                break;
            }
            toks[ntok++] = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r') {
                p++;
            }
            if (*p) {
                *p++ = '\0';
            }
        }
        if (ntok < 2) {
            continue;
        }
        int matched = 0;
        for (int i = 1; i < ntok; i++) {
            if (name_eq(toks[i], node)) {
                matched = 1;
                break;
            }
        }
        if (!matched) {
            continue;
        }
        unsigned char v4[4];
        unsigned char v6[16];
        if (inet_pton(AF_INET, toks[0], v4) == 1) {
            memcpy(v4_addr, v4, 4);
            *have_v4 = 1;
        } else if (inet_pton(AF_INET6, toks[0], v6) == 1) {
            memcpy(v6_addr, v6, 16);
            *have_v6 = 1;
        } else {
            continue; /* not an address line */
        }
        if (!*found) {
            size_t cl = strlen(toks[1]);
            if (cl >= canon_sz) {
                cl = canon_sz - 1;
            }
            memcpy(canon, toks[1], cl);
            canon[cl] = '\0';
            *found = 1;
        }
    }
    close(fd);
    return 1;
}

/* ---- DNS stage ---- */

static int read_resolv_servers(const char *path, char servers[][64],
                               int *nserver) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return 1; /* missing file: no servers */
    }
    *nserver = 0;
    char line[GS_RESOLVER_LINE_MAX];
    int eof = 0;
    char c;
    while (!eof && *nserver < GS_RESOLVER_MAX_SERVERS) {
        size_t n = 0;
        for (;;) {
            ssize_t r = read(fd, &c, 1);
            if (r == 0) {
                eof = 1;
                break;
            }
            if (r < 0) {
                close(fd);
                return 0;
            }
            if (c == '\n') {
                break;
            }
            if (n < sizeof line - 1) {
                line[n++] = c;
            }
        }
        line[n] = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (strncmp(p, "nameserver", 10) != 0) {
            continue;
        }
        p += 10;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        size_t i = 0;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && i < 63) {
            servers[*nserver][i++] = *p++;
        }
        servers[*nserver][i] = '\0';
        if (i > 0) {
            (*nserver)++;
        }
    }
    close(fd);
    return 1;
}

/* QNAME wire encoding: labels of 1-63 bytes, total <= 253, no empty
 * labels, no trailing dot. Returns the length written or 0. */
static size_t encode_qname(unsigned char *buf, size_t cap,
                           const char *name) {
    size_t out = 0;
    size_t total = 0;
    const char *p = name;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t label_len = dot ? (size_t)(dot - p) : strlen(p);
        if (label_len == 0 || label_len > 63) {
            return 0;
        }
        total += label_len;
        if (total > 253 || out + 1 + label_len + 1 > cap) {
            return 0;
        }
        buf[out++] = (unsigned char)label_len;
        memcpy(buf + out, p, label_len);
        out += label_len;
        if (!dot) {
            break;
        }
        p = dot + 1;
    }
    if (out + 1 > cap) {
        return 0;
    }
    buf[out++] = 0;
    return out;
}

/* Reads one (possibly compressed) name. Every compression pointer must
 * point strictly backwards (RFC 1035) and the total number of jumps is
 * capped, so a hostile answer cannot loop or run the output over.
 * Returns the offset just past the name in the message, or -1. */
static int read_name(const unsigned char *msg, size_t msglen,
                     size_t start, char *out, size_t outcap) {
    size_t pos = start;
    size_t after = 0;
    int jumped = 0;
    size_t outpos = 0;
    int jumps = 0;
    for (;;) {
        if (pos >= msglen) {
            return -1;
        }
        unsigned char len = msg[pos];
        if ((len & 0xC0) == 0xC0) {
            if (pos + 2 > msglen) {
                return -1;
            }
            size_t ptr = ((size_t)(len & 0x3F) << 8) | msg[pos + 1];
            if (ptr >= msglen || ptr >= pos) {
                return -1; /* forward or self pointer: reject */
            }
            if (!jumped) {
                after = pos + 2;
                jumped = 1;
            }
            pos = ptr;
            if (++jumps > 64) {
                return -1;
            }
            continue;
        }
        if ((len & 0xC0) != 0) {
            return -1; /* reserved label type */
        }
        if (len == 0) {
            pos++;
            break;
        }
        if (pos + 1 + len > msglen || outpos + len + 1 > outcap) {
            return -1;
        }
        if (outpos > 0) {
            out[outpos++] = '.';
        }
        memcpy(out + outpos, msg + pos + 1, len);
        outpos += len;
        pos += 1 + len;
    }
    out[outpos] = '\0';
    return jumped ? (int)after : (int)pos;
}

/* One A/AAAA exchange over UDP. Returns 0 when at least one address of
 * the family was collected, EAI_NONAME for a definitive "no such name"
 * (NXDOMAIN or an empty answer), EAI_AGAIN when every attempt timed out
 * and EAI_FAIL for a malformed answer or an exhausted CNAME chain. */
static int dns_lookup(const char *node, int qtype,
                      const char servers[][64], int nserver,
                      int *have_v4, int *have_v6,
                      unsigned char v4_addr[4], unsigned char v6_addr[16]) {
    int got_nxdomain = 0;
    int all_timeout = 1;
    static unsigned int id_counter;

    for (int si = 0; si < nserver && !got_nxdomain; si++) {
        int family = AF_INET;
        unsigned char saddr[16];
        if (inet_pton(AF_INET6, servers[si], saddr) == 1) {
            family = AF_INET6;
        } else if (inet_pton(AF_INET, servers[si], saddr) != 1) {
            continue; /* not an address: skip this line */
        }
        for (int attempt = 0; attempt < GS_RESOLVER_DNS_ATTEMPTS; attempt++) {
            int fd = socket(family, SOCK_DGRAM, 0);
            if (fd < 0) {
                continue;
            }
            if (family == AF_INET) {
                struct sockaddr_in sin;
                memset(&sin, 0, sizeof sin);
                sin.sin_family = AF_INET;
                sin.sin_port = htons(53);
                sin.sin_addr.s_addr = htonl(((unsigned)saddr[0] << 24) |
                                            ((unsigned)saddr[1] << 16) |
                                            ((unsigned)saddr[2] << 8) |
                                            (unsigned)saddr[3]);
                if (connect(fd, (struct sockaddr *)&sin, sizeof sin) != 0) {
                    close(fd);
                    continue;
                }
            } else {
                struct sockaddr_in6 sin6;
                memset(&sin6, 0, sizeof sin6);
                sin6.sin6_family = AF_INET6;
                sin6.sin6_port = htons(53);
                memcpy(sin6.sin6_addr.s6_addr, saddr, 16);
                if (connect(fd, (struct sockaddr *)&sin6, sizeof sin6) != 0) {
                    close(fd);
                    continue;
                }
            }

            unsigned char qbuf[GS_RESOLVER_DNS_BUF];
            size_t qpos = 0;
            id_counter++;
            unsigned char id_hi = (unsigned char)((id_counter >> 8) & 0xFF);
            unsigned char id_lo = (unsigned char)(id_counter & 0xFF);
            qbuf[qpos++] = id_hi;
            qbuf[qpos++] = id_lo;
            qbuf[qpos++] = 0x01; /* RD */
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x01; /* QDCOUNT */
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x00;
            size_t qlen = encode_qname(qbuf + qpos, sizeof qbuf - qpos,
                                       node);
            if (qlen == 0) {
                close(fd);
                return EAI_FAIL; /* the name itself cannot be encoded */
            }
            qpos += qlen;
            qbuf[qpos++] = (unsigned char)((qtype >> 8) & 0xFF);
            qbuf[qpos++] = (unsigned char)(qtype & 0xFF);
            qbuf[qpos++] = 0x00;
            qbuf[qpos++] = 0x01; /* QCLASS IN */

            if (send(fd, qbuf, qpos, 0) < 0) {
                close(fd);
                continue;
            }
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            int ready = poll(&pfd, 1, GS_RESOLVER_DNS_TIMEOUT);
            if (ready <= 0) {
                close(fd);
                continue; /* timeout: next attempt */
            }
            all_timeout = 0;
            unsigned char rbuf[GS_RESOLVER_DNS_BUF];
            ssize_t rn = recv(fd, rbuf, sizeof rbuf, 0);
            close(fd);
            if (rn < 12) {
                continue;
            }
            size_t rlen = (size_t)rn;
            if (rbuf[0] != id_hi || rbuf[1] != id_lo) {
                continue;
            }
            if ((rbuf[2] & 0x80) == 0) {
                continue; /* not a response */
            }
            int rcode = rbuf[3] & 0x0F;
            if (rcode == 3) {
                got_nxdomain = 1;
                break;
            }
            if (rcode != 0) {
                continue; /* server failure: next attempt */
            }
            unsigned int qdcount = ((unsigned)rbuf[4] << 8) | rbuf[5];
            unsigned int ancount = ((unsigned)rbuf[6] << 8) | rbuf[7];
    /* ancount is bounded by the buffer: each iteration below advances
     * apos within rbuf and returns on any out-of-bounds access, so a
     * hostile ancount (up to 65535) cannot overflow memory (M9). */
            size_t pos = 12;
            int skip_ok = 1;
            char skip_name[GS_RESOLVER_NAME_MAX];
            for (unsigned int q = 0; q < qdcount; q++) {
                int np = read_name(rbuf, rlen, pos, skip_name,
                                   sizeof skip_name);
                if (np < 0) {
                    skip_ok = 0;
                    break;
                }
                pos = (size_t)np;
                if (pos + 4 > rlen) {
                    skip_ok = 0;
                    break;
                }
                pos += 4; /* QTYPE + QCLASS */
            }
            if (!skip_ok) {
                continue;
            }

            /* Walk the answer section, chasing CNAMEs inside it. */
            char current[GS_RESOLVER_NAME_MAX];
            snprintf(current, sizeof current, "%s", node);
            int chase = 0;
            int failed = 0;
            for (;;) {
                unsigned char addrs[GS_RESOLVER_MAX_RESULTS][16];
                int naddr = 0;
                char cname_target[GS_RESOLVER_NAME_MAX];
                cname_target[0] = '\0';
                size_t apos = pos;
                for (unsigned int a = 0; a < ancount; a++) {
                    char name[GS_RESOLVER_NAME_MAX];
                    int np = read_name(rbuf, rlen, apos, name, sizeof name);
                    if (np < 0) {
                        failed = 1;
                        break;
                    }
                    apos = (size_t)np;
                    if (apos + 10 > rlen) {
                        failed = 1;
                        break;
                    }
                    unsigned int rtype =
                        ((unsigned)rbuf[apos] << 8) | rbuf[apos + 1];
                    unsigned int rclass =
                        ((unsigned)rbuf[apos + 2] << 8) | rbuf[apos + 3];
                    unsigned int rdlen =
                        ((unsigned)rbuf[apos + 8] << 8) | rbuf[apos + 9];
                    apos += 10;
                    if (apos + rdlen > rlen) {
                        failed = 1;
                        break;
                    }
                    if (rclass == 1 && name_eq(name, current)) {
                        if (rtype == (unsigned int)qtype &&
                            ((qtype == 1 && rdlen == 4) ||
                             (qtype == 28 && rdlen == 16))) {
                            if (naddr < GS_RESOLVER_MAX_RESULTS) {
                                memcpy(addrs[naddr], rbuf + apos, rdlen);
                                naddr++;
                            }
                        } else if (rtype == 5) {
                            char target[GS_RESOLVER_NAME_MAX];
                            if (read_name(rbuf, rlen, apos, target,
                                          sizeof target) < 0) {
                                failed = 1;
                                break;
                            }
                            snprintf(cname_target, sizeof cname_target,
                                     "%s", target);
                        }
                    }
                    apos += rdlen;
                }
                if (failed) {
                    return EAI_FAIL;
                }
                if (naddr > 0) {
                    for (int i = 0; i < naddr; i++) {
                        if (qtype == 1 && !*have_v4) {
                            memcpy(v4_addr, addrs[i], 4);
                            *have_v4 = 1;
                        } else if (qtype == 28 && !*have_v6) {
                            memcpy(v6_addr, addrs[i], 16);
                            *have_v6 = 1;
                        }
                    }
                    if ((qtype == 1 && *have_v4) ||
                        (qtype == 28 && *have_v6)) {
                        return 0;
                    }
                    continue; /* more addresses of this family wanted */
                }
                if (cname_target[0]) {
                    if (chase >= GS_RESOLVER_CNAME_LIMIT) {
                        return EAI_FAIL;
                    }
                    snprintf(current, sizeof current, "%s", cname_target);
                    chase++;
                    continue;
                }
                got_nxdomain = 1; /* name exists, no data of this type */
                break;
            }
            if (got_nxdomain) {
                break;
            }
        }
    }
    if (got_nxdomain) {
        return EAI_NONAME;
    }
    if (all_timeout) {
        return EAI_AGAIN;
    }
    /* Every attempt got a response but none parsed: definitive failure,
     * not "no such name" (M2). */
    return EAI_FAIL;
}

/* ---- getaddrinfo ---- */

/* service: strtoul-only (design 4.1). Digits only, value <= 65535;
 * anything else is EAI_SERVICE. /etc/services is never read. */
static int parse_port(const char *service, unsigned *port) {
    if (!service || !*service) {
        return 0;
    }
    size_t len = strlen(service);
    if (len > 5) {
        return 0;
    }
    unsigned long v = 0;
    for (const char *p = service; *p; p++) {
        if (*p < '0' || *p > '9') {
            return 0;
        }
        v = v * 10 + (unsigned long)(*p - '0');
        if (v > 65535UL) {
            return 0;
        }
    }
    *port = (unsigned)v;
    return 1;
}

int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res) {
    if (!res) {
        return EAI_NONAME;
    }
    *res = NULL;
    int flags = hints ? hints->ai_flags : 0;
    int family = hints ? hints->ai_family : AF_UNSPEC;
    int socktype = hints ? hints->ai_socktype : 0;
    int protocol = hints ? hints->ai_protocol : 0;
    int known_flags = AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST |
                      AI_V4MAPPED | AI_ALL | AI_ADDRCONFIG |
                      AI_NUMERICSERV;
    if (flags & ~known_flags) {
        return EAI_BADFLAGS;
    }
    if (family != AF_UNSPEC && family != AF_INET && family != AF_INET6) {
        return EAI_FAMILY;
    }
    if (socktype != 0 && socktype != SOCK_STREAM &&
        socktype != SOCK_DGRAM) {
        return EAI_SOCKTYPE;
    }
    if (protocol != 0) {
        if ((socktype == SOCK_DGRAM && protocol != IPPROTO_UDP) ||
            (socktype == SOCK_STREAM && protocol != IPPROTO_TCP) ||
            (socktype == 0 && protocol != IPPROTO_UDP &&
             protocol != IPPROTO_TCP)) {
            return EAI_SOCKTYPE;
        }
    }
    if (!node && !service) {
        return EAI_NONAME;
    }
    unsigned port = 0;
    if (service && !parse_port(service, &port)) {
        return EAI_SERVICE;
    }

    int want_v4 = (family == AF_INET || family == AF_UNSPEC);
    int want_v6 = (family == AF_INET6 || family == AF_UNSPEC);
    if (flags & AI_ADDRCONFIG) {
        if (want_v4) {
            int ac = addrconfig(AF_INET);
            if (ac < 0) {
                return EAI_SYSTEM;
            }
            if (!ac) {
                want_v4 = 0;
            }
        }
        if (want_v6) {
            int ac = addrconfig(AF_INET6);
            if (ac < 0) {
                return EAI_SYSTEM;
            }
            if (!ac) {
                want_v6 = 0;
            }
        }
    }
    if (!want_v4 && !want_v6) {
        return EAI_NONAME;
    }

    /* The documented default when hints leave the socktype open: one
     * SOCK_STREAM/IPPROTO_TCP entry per address. */
    int st = socktype ? socktype : SOCK_STREAM;
    int proto = protocol;
    if (proto == 0) {
        proto = (st == SOCK_DGRAM) ? IPPROTO_UDP : IPPROTO_TCP;
    }

    struct addrinfo *head = NULL;
    struct addrinfo *tail = NULL;

    /* node == NULL: loopback, or the wildcard with AI_PASSIVE. */
    if (!node) {
        unsigned char v4[4] = {0, 0, 0, 0};
        unsigned char v6[16] = {0};
        if (!(flags & AI_PASSIVE)) {
            v4[0] = 127;
            v4[3] = 1;
            v6[15] = 1;
        }
        if (want_v4) {
            struct addrinfo *e = make_entry(AF_INET, v4, st, proto, port,
                                            NULL);
            if (!e) {
                return EAI_MEMORY;
            }
            head = tail = e;
        }
        if (want_v6) {
            struct addrinfo *e = make_entry(AF_INET6, v6, st, proto, port,
                                            NULL);
            if (!e) {
                free_list(head);
                return EAI_MEMORY;
            }
            if (!head) {
                head = tail = e;
            } else {
                tail->ai_next = e;
            }
            tail = e;
        }
        *res = head;
        return 0;
    }

    /* numeric stage */
    unsigned char numeric_addr[16];
    int numeric_family = 0;
    if (inet_pton(AF_INET, node, numeric_addr) == 1) {
        numeric_family = AF_INET;
    } else if (inet_pton(AF_INET6, node, numeric_addr) == 1) {
        numeric_family = AF_INET6;
    }
    if (numeric_family) {
        if ((numeric_family == AF_INET && !want_v4) ||
            (numeric_family == AF_INET6 && !want_v6)) {
            return EAI_NONAME;
        }
        struct addrinfo *e = make_entry(numeric_family, numeric_addr, st,
                                        proto, port,
                                        (flags & AI_CANONNAME) ? node : NULL);
        if (!e) {
            return EAI_MEMORY;
        }
        *res = e;
        return 0;
    }
    if (flags & AI_NUMERICHOST) {
        return EAI_NONAME;
    }

    /* hosts stage */
    {
        int have_v4 = 0, have_v6 = 0;
        unsigned char v4[4] = {0};
        unsigned char v6[16] = {0};
        char canon_buf[GS_RESOLVER_LINE_MAX];
        canon_buf[0] = '\0';
        int found = 0;
        const char *hosts_path = getenv("GS_LIBC_HOSTS_FILE");
        if (!hosts_path) {
            hosts_path = "/etc/hosts";
        }
        if (!parse_hosts(hosts_path, node, &have_v4, &have_v6, v4, v6,
                         canon_buf, sizeof canon_buf, &found)) {
            return EAI_SYSTEM;
        }
        const char *canon = (flags & AI_CANONNAME && found)
                                ? canon_buf
                                : NULL;
        if (have_v4 && want_v4) {
            struct addrinfo *e = make_entry(AF_INET, v4, st, proto, port,
                                            canon);
            if (!e) {
                return EAI_MEMORY;
            }
            head = tail = e;
        }
        if (have_v6 && want_v6) {
            struct addrinfo *e = make_entry(AF_INET6, v6, st, proto, port,
                                            canon);
            if (!e) {
                free_list(head);
                return EAI_MEMORY;
            }
            if (!head) {
                head = tail = e;
            } else {
                tail->ai_next = e;
                tail = e;
            }
        }
        if (head) {
            *res = head;
            return 0;
        }
        if (found) {
            /* the name is in the hosts file, but not for a wanted
             * family: no DNS, the answer is definitive. */
            return EAI_NONAME;
        }
    }

    /* DNS stage (design 4.1): UDP A/AAAA, 1 s timeout, 2 attempts,
     * 2 qtypes -> at most 8 s total; CNAME chase inside the answer
     * (limit 8), no TCP, no EDNS. */
    {
        char servers[GS_RESOLVER_MAX_SERVERS][64];
        int nserver = 0;
        const char *resolv_path = getenv("GS_LIBC_RESOLV_FILE");
        if (!resolv_path) {
            resolv_path = "/etc/resolv.conf";
        }
        if (!read_resolv_servers(resolv_path, servers, &nserver)) {
            return EAI_SYSTEM;
        }
        if (nserver == 0) {
            return EAI_NONAME; /* nothing to ask: definitive */
        }
        int have_v4 = 0, have_v6 = 0;
        unsigned char v4[4] = {0};
        unsigned char v6[16] = {0};
        int rc = EAI_NONAME;
        if (want_v4) {
            rc = dns_lookup(node, 1, servers, nserver,
                            &have_v4, &have_v6, v4, v6);
        }
        if (want_v6 && !(want_v4 && have_v4)) {
            int rc6 = dns_lookup(node, 28, servers, nserver,
                                 &have_v4, &have_v6, v4, v6);
            if (have_v6) {
                rc = 0;
            } else if (rc == 0) {
                /* v4 already succeeded: keep it */
            } else if (rc6 == EAI_FAIL || rc6 == EAI_AGAIN) {
                rc = rc6;
            }
        }
        if (!have_v4 && !have_v6) {
            return rc;
        }
        if (have_v4) {
            struct addrinfo *e = make_entry(AF_INET, v4, st, proto, port,
                                            (flags & AI_CANONNAME) ? node
                                                                   : NULL);
            if (!e) {
                return EAI_MEMORY;
            }
            head = tail = e;
        }
        if (have_v6) {
            struct addrinfo *e = make_entry(AF_INET6, v6, st, proto, port,
                                            (flags & AI_CANONNAME) ? node
                                                                   : NULL);
            if (!e) {
                free_list(head);
                return EAI_MEMORY;
            }
            if (!head) {
                head = tail = e;
            } else {
                tail->ai_next = e;
                tail = e;
            }
        }
        *res = head;
        return 0;
    }
}

void freeaddrinfo(struct addrinfo *res) {
    free_list(res);
}

/* ---- getnameinfo ---- */

/* Numeric output only: no reverse DNS by design (spec 4.1). NI_NAMEREQD
 * can never be satisfied and fails with EAI_NONAME; NI_NOFQDN and
 * NI_DGRAM are accepted and have no effect on numeric output. */
int getnameinfo(const struct sockaddr *sa, socklen_t salen,
                char *host, socklen_t hostlen, char *serv,
                socklen_t servlen, int flags) {
    int known = NI_NUMERICHOST | NI_NUMERICSERV | NI_NOFQDN |
                NI_NAMEREQD | NI_DGRAM;
    if (flags & ~known) {
        return EAI_BADFLAGS;
    }
    if (!sa) {
        return EAI_FAMILY;
    }
    if (salen < sizeof(sa_family_t)) {
        return EAI_FAMILY;
    }
    unsigned port;
    if (sa->sa_family == AF_INET) {
        if (salen < sizeof(struct sockaddr_in)) {
            return EAI_FAMILY;
        }
        port = ntohs(((const struct sockaddr_in *)sa)->sin_port);
    } else if (sa->sa_family == AF_INET6) {
        if (salen < sizeof(struct sockaddr_in6)) {
            return EAI_FAMILY;
        }
        port = ntohs(((const struct sockaddr_in6 *)sa)->sin6_port);
    } else {
        return EAI_FAMILY;
    }
    if (flags & NI_NAMEREQD) {
        return EAI_NONAME;
    }
    if (host && hostlen > 0) {
        char host_buf[INET6_ADDRSTRLEN];
        const void *addr;
        if (sa->sa_family == AF_INET) {
            addr = &((const struct sockaddr_in *)sa)->sin_addr;
            if (!inet_ntop(AF_INET, addr, host_buf, sizeof host_buf)) {
                return EAI_SYSTEM;
            }
        } else {
            addr = &((const struct sockaddr_in6 *)sa)->sin6_addr;
            if (!inet_ntop(AF_INET6, addr, host_buf, sizeof host_buf)) {
                return EAI_SYSTEM;
            }
        }
        size_t host_need = strlen(host_buf) + 1;
        if (host_need > hostlen) {
            return EAI_OVERFLOW;
        }
        /* validate serv before writing anything (M6) */
        char serv_buf[32];
        size_t serv_need = 0;
        if (serv && servlen > 0) {
            snprintf(serv_buf, sizeof serv_buf, "%u", port);
            serv_need = strlen(serv_buf) + 1;
            if (serv_need > servlen) {
                return EAI_OVERFLOW;
            }
        }
        memcpy(host, host_buf, host_need);
        if (serv && servlen > 0) {
            memcpy(serv, serv_buf, serv_need);
        }
        return 0;
    }
    if (serv && servlen > 0) {
        char serv_buf[32];
        snprintf(serv_buf, sizeof serv_buf, "%u", port);
        size_t serv_need = strlen(serv_buf) + 1;
        if (serv_need > servlen) {
            return EAI_OVERFLOW;
        }
        memcpy(serv, serv_buf, serv_need);
    }
    return 0;
}
