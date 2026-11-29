/* errno for the bare-metal target: there are no threads and no TLS
 * setup, so the Linux targets' __thread slot (core/errno.c) cannot be
 * used. One static int is the whole errno state; the public errno
 * macro still expands to *__errno_location().
 */

#include <errno.h>

static int bare_errno;

int *__errno_location(void) {
    return &bare_errno;
}
