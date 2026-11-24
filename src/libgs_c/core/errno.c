#include <errno.h>

/*
 * One errno slot per thread. Local-exec TLS places it below the thread
 * pointer, which __gs_tls_init sets from the program's PT_TLS image.
 */
__thread int __gs_errno;

int *__errno_location(void) {
    return &__gs_errno;
}
