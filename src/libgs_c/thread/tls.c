#include "tcb.h"

#include "internal.h"

#include <stddef.h>
#include <stdint.h>

#if !defined(_WIN32)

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

/*
 * Raw mmap flags and the x86-64 arch_prctl selector for __gs_tls_init:
 * it runs before any TLS exists, so it cannot call the wrappers from
 * <sys/mman.h>, which report failure through errno, and errno itself
 * lives in TLS.
 */
#define GS_PROT_READ 0x1
#define GS_PROT_WRITE 0x2
#define GS_MAP_PRIVATE 0x2
#define GS_MAP_ANONYMOUS 0x20
#define GS_ARCH_SET_FS 0x1002

extern const unsigned char __ehdr_start[];

static struct gs_tls_image gs_image;
static int gs_image_valid;

/*
 * Rounds up to an alignment, as both TLS layouts do for the image.
 *
 * x86-64 runs variant 2: align_up(p_memsz, p_align) bytes with the
 * thread pointer at the end (inside the TCB), so R_X86_64_TPOFF32
 * offsets are negative from %fs.
 *
 * aarch64 runs variant 1: the thread pointer is the mapping base, the
 * image starts R = max(p_align, 16) bytes above it, because that is the
 * constant the linker folds into every access (offset(var) =
 * st_value(var) + R), and the TCB follows the image.
 */
static unsigned long align_up(unsigned long value, unsigned long align) {
    return (value + align - 1) & ~(align - 1);
}

/* The gap between the thread pointer and the image start: zero on
 * x86-64, R on aarch64. */
static unsigned long tls_gap(unsigned long align) {
#if defined(__aarch64__)
    return align > 16 ? align : 16;
#else
    (void)align;
    return 0;
#endif
}

/* The image region of a mapping holding memsz bytes at alignment
 * `align`: padded to the gap on aarch64 so the TCB keeps the alignment
 * of the largest variable, and to p_align on x86-64. */
static unsigned long tls_bytes(unsigned long memsz, unsigned long align) {
#if defined(__aarch64__)
    return align_up(memsz, tls_gap(align));
#else
    return align_up(memsz, align ? align : 1);
#endif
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
        unsigned long gap;
        unsigned long size;
        unsigned long total;
        unsigned long k;
        const unsigned char *image;
        unsigned char *mapping;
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
        gap = tls_gap(align);
        size = tls_bytes(p->p_memsz, align);
        /* mmap is page-aligned, which covers every p_align up to 4096
         * and gives the aarch64 thread pointer its TP % R == 0. */
        total = gap + size + sizeof(struct gs_tcb);
        r = __gs_syscall6(SYS_mmap, 0, (long)total,
                          GS_PROT_READ | GS_PROT_WRITE,
                          GS_MAP_PRIVATE | GS_MAP_ANONYMOUS, -1, 0);
        if (r < 0) {
            /* Without a block no TLS variable, errno included, is
             * reachable, so the program cannot continue. */
            _exit(127);
        }
        mapping = (unsigned char *)r;
        block = mapping + gap;
        image = (const unsigned char *)(uintptr_t)p->p_vaddr;
        for (k = 0; k < p->p_filesz; k++) {
            block[k] = image[k];
        }
        for (k = p->p_filesz; k < size; k++) {
            block[k] = 0;
        }
        tcb = (struct gs_tcb *)(void *)(block + size);
        tcb->self = tcb;
        /* The mapping base, not the image: on aarch64 it is the thread
         * pointer clone hands to the kernel, and __gs_tls_tcb_free
         * unmaps from it. */
        tcb->tls_block = mapping;
#if defined(__aarch64__)
        /* Variant 1 leaves the gap below the image free; its first word
         * is the self-pointer __gs_tcb_self reads through TP. */
        *(struct gs_tcb **)(void *)mapping = tcb;
#endif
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
#if defined(__aarch64__)
        /* arm64 has no arch_prctl and the kernel leaves tpidr_el0 zero
         * at _start, so the main thread installs its own thread pointer.
         * The isb makes the write visible to the TLS accesses that
         * follow, as the architecture requires after a direct write to
         * a system register. */
        __asm__ __volatile__("msr tpidr_el0, %0\n\tisb"
                             :
                             : "r"((unsigned long)(void *)mapping)
                             : "memory");
#else
        if (__gs_syscall6(SYS_arch_prctl, GS_ARCH_SET_FS, (long)tcb,
                          0, 0, 0, 0) < 0) {
            _exit(127);
        }
#endif
        return tcb;
    }
    return 0;
}

const struct gs_tls_image *__gs_tls_image(void) {
    return gs_image_valid ? &gs_image : 0;
}

void *__gs_tcb_self(void) {
#if defined(__aarch64__)
    unsigned long tp;
    void *self;

    /* Variant 1: the thread pointer is the mapping base, whose first
     * word __gs_tls_init and __gs_tls_tcb_new left as the TCB. The
     * kernel does not fill tpidr_el0 before the first install, so a
     * zero register means there is no TCB yet. */
    __asm__ __volatile__("mrs %0, tpidr_el0" : "=r"(tp));
    if (!tp) {
        return 0;
    }
    __asm__ __volatile__("ldr %0, [%1]" : "=r"(self) : "r"(tp));
    return self;
#else
    void *self;
    __asm__ __volatile__("movq %%fs:0, %0" : "=r"(self));
    return self;
#endif
}

/* The monotonic id of the calling thread's record (the lock-owner key
 * for stdio and anything else that must survive record reuse). Ids are
 * handed out by this thread alone for its own record, so the load,
 * the bump and the store need no lock; the counter itself is atomic
 * because the first id of every thread races at startup. */
static volatile unsigned long gs_tcb_next_id;

unsigned long __gs_tcb_id(void) {
    struct gs_tcb *self = __gs_tcb_self();
    unsigned long id;

    if (!self) {
        return 0;
    }
    id = __atomic_load_n(&self->id, __ATOMIC_RELAXED);
    if (!id) {
        id = __atomic_add_fetch(&gs_tcb_next_id, 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&self->id, id, __ATOMIC_RELAXED);
    }
    return id;
}

/* The image and gap bytes of the program's TLS block, 0 without TLS. */
static unsigned long tls_block_bytes(void) {
    const struct gs_tls_image *image = __gs_tls_image();
    if (!image) {
        return 0;
    }
    return tls_gap(image->align) + tls_bytes(image->memsz, image->align);
}

struct gs_tcb *__gs_tls_tcb_new(void) {
    const struct gs_tls_image *image = __gs_tls_image();
    unsigned long gap = image ? tls_gap(image->align) : 0;
    unsigned long size = image ? tls_bytes(image->memsz, image->align) : 0;
    unsigned long total = gap + size + sizeof(struct gs_tcb);
    unsigned char *block;
    struct gs_tcb *tcb;
    unsigned long k;
    void *mapping;

    mapping = mmap(0, total, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
        return 0;
    }
    block = (unsigned char *)mapping + gap;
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
    /* The mapping base, which is the thread pointer clone installs on
     * aarch64; the self-pointer slot at TP + 0 makes __gs_tcb_self
     * return the TCB from there too. */
    tcb->tls_block = mapping;
#if defined(__aarch64__)
    *(struct gs_tcb **)(void *)mapping = tcb;
#endif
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

#else /* _WIN32: the windows TLS model */

#include <win/win_base.h>

/*
 * The windows gs_tcb (design S8 4.7): the thread record the creator
 * allocates is installed here at thread start, and the pointer lives
 * in one __thread variable served by the emutls provider. The ELF/TEB
 * mechanics above do not exist on this target: mingw compiles every
 * __thread variable into __emutls_get_address calls (spike Task 1,
 * section 4 - native PE-TLS is unreachable in this toolchain), so no
 * %fs-based read can work. The main thread has no creator: its record
 * is a static zero-filled object in BSS, so pthread_self() cannot fail
 * on an allocation (POSIX: pthread_self does not fail) and the keys
 * start empty, the joinable-exit fields neutral.
 */
static __thread struct gs_tcb *gs_tcb_cur;
static struct gs_tcb gs_tcb_main;

void *__gs_tcb_self(void) {
    if (!gs_tcb_cur) {
        gs_tcb_cur = &gs_tcb_main;
    }
    return gs_tcb_cur;
}

static volatile unsigned long gs_tcb_next_id;

unsigned long __gs_tcb_id(void) {
    struct gs_tcb *self = __gs_tcb_self();
    unsigned long id = __atomic_load_n(&self->id, __ATOMIC_RELAXED);
    if (!id) {
        id = __atomic_add_fetch(&gs_tcb_next_id, 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&self->id, id, __ATOMIC_RELAXED);
    }
    return id;
}

void __gs_tcb_install(struct gs_tcb *tcb) {
    gs_tcb_cur = tcb;
}

#endif
