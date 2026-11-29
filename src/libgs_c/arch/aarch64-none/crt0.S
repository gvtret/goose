/* Bare-metal entry point: no kernel, no loader beyond the one that
 * places the ELF segments at their physical addresses.
 *
 * The ELF's second LOAD segment carries .data at its load address
 * (__data_load_start, the end of .text) while its virtual address is
 * __data_start (a separate, page-aligned VMA). Nothing copies it there:
 * this stub does, then zeroes .bss, calls main and parks in wfi.
 * Without the copy every initialized global would hold whatever the
 * load image left at its VMA, which link.ld deliberately keeps apart.
 *
 * Only positional, non-PIC code: every address comes from a literal
 * pool entry the linker resolves at link time (absolute R_AARCH64_ABS64),
 * and there is no svc: a bare target has no kernel ABI to call.
 */

.section .text.start
.globl _start
.type _start, @function
_start:
    /* SP from the top of the .stack section, forced to 16-byte
     * alignment as AAPCS64 requires at every call boundary. SP is not a
     * valid destination of a logical immediate, so it goes through x1. */
    ldr x1, =_stack_top
    and x1, x1, #-16
    mov sp, x1

    /* Copy .data from its load address to its virtual address. A byte
     * loop is enough: the section is tiny and no alignment or tail-size
     * assumption can make it skip a final partial word. */
    ldr x0, =__data_load_start
    ldr x1, =__data_start
    ldr x2, =__data_end
1:
    cmp x1, x2
    b.hs 2f
    ldrb w3, [x0], #1
    strb w3, [x1], #1
    b 1b
2:
    /* Zero .bss: NOLOAD means the load image holds no bytes for it, so
     * C's zero-initialization contract depends on this loop alone. */
    ldr x0, =__bss_start
    ldr x1, =_end
3:
    cmp x0, x1
    b.hs 4f
    strb wzr, [x0], #1
    b 3b
4:
    bl main
    /* main returning is a failure on a bare target (there is no exit
     * syscall), so the program stops here forever instead of returning
     * into unmapped memory. */
5:
    wfi
    b 5b
.size _start, . - _start

.section .note.GNU-stack,"",@progbits
