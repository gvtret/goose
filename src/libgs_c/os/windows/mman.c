/* gs_os_alloc/gs_os_free for the x86_64-windows target.
 *
 * Linux gs_os_alloc uses mmap with MAP_PRIVATE|MAP_ANONYMOUS in 1 MiB
 * chunks (GS_CHUNK = 1024*1024). The malloc.c invariant is that
 * gs_os_alloc returns exact-size payloads and gs_os_free receives the
 * same base and size. On Windows we use VirtualAlloc with MEM_RESERVE
 * and MEM_COMMIT, PAGE_READWRITE, matching the 1 MiB chunk size.
 * VirtualFree(MEM_RELEASE) unmaps by the base address.
 *
 * Chunk size decision: match Linux GS_CHUNK (1 MiB). Windows allocation
 * granularity is 64 KiB; 1 MiB is a multiple and avoids fragmentation.
 * This preserves malloc.c's carve() logic and its GS_CHUNK constant.
 */
#include <win/win_base.h>
#include "internal.h"

/* GS_CHUNK from malloc.c: 1 MiB. We use the same so carve() logic is
 * identical and the only difference is the OS grantor. */
#define GS_CHUNK (1024u * 1024u)

void *gs_os_alloc(size_t size)
{
    void *ptr = VirtualAlloc(0, size, MEM_RESERVE | MEM_COMMIT,
                             PAGE_READWRITE);
    return ptr;
}

void gs_os_free(void *ptr, size_t size)
{
    (void)size;
    if (ptr) {
        VirtualFree(ptr, 0, MEM_RELEASE);
    }
}