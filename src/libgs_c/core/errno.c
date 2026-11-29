#include <errno.h>

/*
 * One errno slot per thread. Local-exec TLS places it relative to the
 * thread pointer: on x86-64 (variant 2) below it, because TPOFF32
 * offsets are negative from %fs; on aarch64 (variant 1) above it, in
 * the image that starts max(p_align, 16) bytes past the pointer.
 * __gs_tls_init builds either layout from the program's PT_TLS image.
 */
__thread int __gs_errno;

int *__errno_location(void) {
    return &__gs_errno;
}
