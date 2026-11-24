#include "tcb.h"

#include "internal.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

/*
 * The ELF64 headers __gs_tls_init reads. They are defined here rather
 * than in a shared header: libgs_c has no public <elf.h> yet, and only
 * the fields below are used.
 */
struct gs_ehdr {
    unsigned char e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
};

struct gs_phdr {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
};

#define GS_PT_TLS 7  /* p_type of the thread-local storage segment */

/* The structures above must match ELF64 at the fields read below; a
 * layout typo would otherwise show up as a crash while copying. */
_Static_assert(sizeof(struct gs_ehdr) == 64, "ELF64 file header size");
_Static_assert(offsetof(struct gs_ehdr, e_phoff) == 32, "ELF64 e_phoff");
_Static_assert(offsetof(struct gs_ehdr, e_phentsize) == 54,
               "ELF64 e_phentsize");
_Static_assert(offsetof(struct gs_ehdr, e_phnum) == 56, "ELF64 e_phnum");
_Static_assert(sizeof(struct gs_phdr) == 56, "ELF64 program header size");
_Static_assert(offsetof(struct gs_phdr, p_vaddr) == 16, "PT_TLS p_vaddr");
_Static_assert(offsetof(struct gs_phdr, p_filesz) == 32, "PT_TLS p_filesz");
_Static_assert(offsetof(struct gs_phdr, p_memsz) == 40, "PT_TLS p_memsz");
_Static_assert(offsetof(struct gs_phdr, p_align) == 48, "PT_TLS p_align");

/* mmap and arch_prctl values, until <sys/mman.h> and the arch header
 * arrive (task 4 and the pthread task). */
#define GS_PROT_READ 0x1
#define GS_PROT_WRITE 0x2
#define GS_MAP_PRIVATE 0x2
#define GS_MAP_ANONYMOUS 0x20
#define GS_ARCH_SET_FS 0x1002

extern const unsigned char __ehdr_start[];

static struct gs_tls_image gs_image;
static int gs_image_valid;

/*
 * x86-64 TLS variant 2 as the linker lays the static block out:
 * align_up(p_memsz, p_align) bytes with the thread pointer at the end, so
 * R_X86_64_TPOFF32 offsets are negative from %fs.
 */
static unsigned long align_up(unsigned long value, unsigned long align) {
    return (value + align - 1) & ~(align - 1);
}

/* A new TCB starts with no thread-specific values under any key. */
static void clear_keys(struct gs_tcb *tcb) {
    unsigned int i;

    for (i = 0; i < PTHREAD_KEYS_MAX; i++) {
        tcb->keys[i] = 0;
    }
}

void *__gs_tls_init(unsigned long stack_top) {
    const struct gs_ehdr *eh =
        (const struct gs_ehdr *)(const void *)__ehdr_start;
    /* The program is static and non-PIE: the program header table is
     * mapped at the image base plus the file offset, no load bias. */
    const struct gs_phdr *ph = (const struct gs_phdr *)(const void *)
        (__ehdr_start + eh->e_phoff);

    if (eh->e_phentsize != sizeof(struct gs_phdr)) {
        /* The table is not the ELF64 array the structures above model. */
        _exit(127);
    }

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const struct gs_phdr *p = &ph[i];
        unsigned long align;
        unsigned long size;
        unsigned long total;
        unsigned long k;
        const unsigned char *image;
        unsigned char *block;
        struct gs_tcb *tcb;
        long r;

        if (p->p_type != GS_PT_TLS || p->p_memsz == 0) {
            continue;
        }
        /* A template larger than its segment cannot be copied safely. */
        if (p->p_filesz > p->p_memsz) {
            _exit(127);
        }
        align = p->p_align ? p->p_align : 1;
        size = align_up(p->p_memsz, align);
        /* mmap is page-aligned, which covers every p_align up to 4096. */
        total = size + sizeof(struct gs_tcb);
        r = __gs_syscall6(SYS_mmap, 0, (long)total,
                          GS_PROT_READ | GS_PROT_WRITE,
                          GS_MAP_PRIVATE | GS_MAP_ANONYMOUS, -1, 0);
        if (r < 0) {
            /* Without a block no TLS variable, errno included, is
             * reachable, so the program cannot continue. */
            _exit(127);
        }
        block = (unsigned char *)r;
        image = (const unsigned char *)(uintptr_t)p->p_vaddr;
        for (k = 0; k < p->p_filesz; k++) {
            block[k] = image[k];
        }
        for (k = p->p_filesz; k < size; k++) {
            block[k] = 0;
        }
        tcb = (struct gs_tcb *)(void *)(block + size);
        tcb->self = tcb;
        tcb->tls_block = block;
        /* __gs_start_c fills stack_lo from RLIMIT_STACK right after
         * this; the top came from crt0. */
        tcb->stack_lo = 0;
        tcb->stack_hi = stack_top;
        /* The main thread's tid, as pthread_self reports it. */
        tcb->ctid = (int)__gs_syscall6(SYS_gettid, 0, 0, 0, 0, 0, 0);
        tcb->result = 0;
        tcb->detached = 0;
        tcb->deferred_next = 0;
        tcb->exiting = 0;
        clear_keys(tcb);
        gs_image.vaddr = image;
        gs_image.filesz = p->p_filesz;
        gs_image.memsz = p->p_memsz;
        gs_image.align = align;
        gs_image_valid = 1;
        if (__gs_syscall6(SYS_arch_prctl, GS_ARCH_SET_FS, (long)tcb,
                          0, 0, 0, 0) < 0) {
            _exit(127);
        }
        return tcb;
    }
    return 0;
}

const struct gs_tls_image *__gs_tls_image(void) {
    return gs_image_valid ? &gs_image : 0;
}

void *__gs_tcb_self(void) {
    void *self;
    __asm__ __volatile__("movq %%fs:0, %0" : "=r"(self));
    return self;
}

/* The aligned TLS block size of the program's image, 0 without TLS. */
static unsigned long tls_block_bytes(void) {
    const struct gs_tls_image *image = __gs_tls_image();
    if (!image) {
        return 0;
    }
    return align_up(image->memsz, image->align ? image->align : 1);
}

struct gs_tcb *__gs_tls_tcb_new(void) {
    const struct gs_tls_image *image = __gs_tls_image();
    unsigned long size = tls_block_bytes();
    unsigned long total = size + sizeof(struct gs_tcb);
    unsigned char *block;
    struct gs_tcb *tcb;
    unsigned long k;
    void *mapping;

    mapping = mmap(0, total, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
        return 0;
    }
    block = (unsigned char *)mapping;
    if (image) {
        const unsigned char *source = (const unsigned char *)image->vaddr;
        /* The initial image, not the parent's live block: worker TLS
         * starts exactly as the program was laid out. */
        for (k = 0; k < image->filesz; k++) {
            block[k] = source[k];
        }
        for (; k < size; k++) {
            block[k] = 0;
        }
    }
    tcb = (struct gs_tcb *)(void *)(block + size);
    tcb->self = tcb;
    tcb->tls_block = block;
    tcb->stack_lo = 0;
    tcb->stack_hi = 0;
    tcb->ctid = 0;
    tcb->result = 0;
    tcb->detached = 0;
    tcb->deferred_next = 0;
    tcb->exiting = 0;
    clear_keys(tcb);
    return tcb;
}

void __gs_tls_tcb_free(struct gs_tcb *tcb) {
    if (!tcb) {
        return;
    }
    munmap(tcb->tls_block, tls_block_bytes() + sizeof(struct gs_tcb));
}
