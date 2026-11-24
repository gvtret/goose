#ifndef GS_TCB_H
#define GS_TCB_H

/*
 * x86-64 TLS variant 2: the thread control block sits immediately above
 * the thread's TLS block and %fs:0 points at it, so every TLS variable
 * has a negative offset from %fs. Local-exec model only. This header is
 * private to libgs_c; worker threads (task 11) build the same layout.
 */
struct gs_tcb {
    struct gs_tcb *self;
    void *tls_block;
    unsigned long stack_lo, stack_hi;
    int ctid;
};

/*
 * A program's PT_TLS header, kept for worker threads, which copy the
 * initial image into their own blocks.
 */
struct gs_tls_image {
    const void *vaddr;
    unsigned long filesz, memsz, align;
};

/*
 * Maps the main thread's TLS block and TCB, copies .tdata, zeroes .tbss
 * and sets %fs; returns the TCB, or NULL when there is no TLS image, in
 * which case %fs is left at 0 and arch_prctl is not called.
 */
void *__gs_tls_init(unsigned long stack_top);

/* The TLS image descriptor, or NULL when the program has no TLS. */
const struct gs_tls_image *__gs_tls_image(void);

/* The TCB of the calling thread, read from %fs:0. */
void *__gs_tcb_self(void);

#endif
