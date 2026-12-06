#ifndef GS_SYS_UN_H
#define GS_SYS_UN_H

#include <stddef.h>
#include <sys/socket.h>

/* The UNIX-domain address: sun_path holds a NUL-terminated path when
 * it fits; the struct matches the kernel's sockaddr_un, 110 bytes. */
struct sockaddr_un {
    sa_family_t sun_family;
    char sun_path[108];
};

_Static_assert(sizeof(struct sockaddr_un) == 110,
               "struct sockaddr_un must match the kernel layout");

#endif
