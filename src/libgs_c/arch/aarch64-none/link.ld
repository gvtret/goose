/* Linker script for the bare-metal aarch64-none target.
 *
 * Two LOAD segments: an RX one for code and read-only data, and an RW
 * one for .data, .bss and the stack. Splitting them is what keeps the
 * ELF free of an RWX segment (a single segment over .text and .data
 * makes ld warn "LOAD segment with RWX permissions" and would let a
 * stray store rewrite code).
 *
 * .data gets its own virtual address, a page above .text, while its
 * load address (LMA) stays at the end of .text: the loader places the
 * initialized image there, and crt0 copies it to __data_start. The
 * symbols below are the contract crt0.S implements.
 *
 * Addresses are absolute: the target is non-PIE and there is no
 * address-space layout to query at run time.
 */

ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);   /* R + X */
    data PT_LOAD FLAGS(6);   /* R + W, never E */
}

SECTIONS
{
    . = 0x40000000;

    .text : {
        /* _start first, so the entry point is the first byte of the
         * image; KEEP also survives a --gc-sections link. */
        KEEP(*(.text.start))
        *(.text .text.*)
    } :text

    .rodata : {
        *(.rodata .rodata.*)
    } :text

    /* The data load image starts at the end of the RX segment, on a
     * page boundary, so the RW segment's file offset stays aligned. */
    . = ALIGN(0x1000);
    __data_load_start = .;

    .data 0x40010000 : AT(__data_load_start)
    {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(8);
        __data_end = .;
    } :data

    .bss (NOLOAD) :
    {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        _end = .;
    } :data

    /* 64 KiB of stack, NOLOAD: it occupies address space and memory
     * size only, never file bytes. The stack grows down from
     * _stack_top, which crt0 loads into SP. */
    . = ALIGN(16);
    .stack (NOLOAD) :
    {
        . = . + 0x10000;
        _stack_top = .;
    } :data
}
