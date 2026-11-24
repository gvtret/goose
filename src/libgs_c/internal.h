#ifndef GS_INTERNAL_H
#define GS_INTERNAL_H

#include <stddef.h>

/*
 * A private header for symbols shared between translation units or
 * defined in assembly. Public headers stay under include/.
 */

/* arch/x86_64/syscall.S: the syscall instruction every wrapper calls. */
long __gs_syscall6(long number, long a1, long a2, long a3,
                   long a4, long a5, long a6);

/* Called from _start in arch/x86_64/crt0.S. */
void __gs_start_c(int argc, char **argv, char **envp,
                  unsigned long stack_top, unsigned long *auxv);

/* The auxiliary vector saved by __gs_start_c; NULL before that runs. */
extern unsigned long *__gs_auxv;

/* The current thread's TCB; valid after __gs_tls_init. */
void *__gs_tcb_self(void);

/* OS hooks the core allocator uses; the Linux layer implements them. */
void *gs_os_alloc(size_t size);
void gs_os_free(void *ptr, size_t size);

#endif
