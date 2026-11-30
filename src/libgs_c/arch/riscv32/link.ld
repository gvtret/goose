/* Linker script for the bare-metal riscv32-none target: the qemu
 * "virt" machine, whose RAM starts at 0x80000000. The same script
 * serves as the base for the ESP32-C3 map (Task 5), so the symbols and
 * segment shape stay identical.
 *
 * Two LOAD segments: an RX one for code and read-only data, and an RW
 * one for .data, .bss and the stack. Splitting them is what keeps the
 * ELF free of an RWX segment (a single segment over .text and .data
 * makes ld warn "LOAD segment with RWX permissions" and would let a
 * stray store rewrite code).
 *
 * .data gets its own virtual address 64 KiB above the end of the RX
 * segment, while its load address (LMA) stays at that end: the loader
 * places the initialized image there, and crt0 copies it to
 * __data_start. The gap is deliberate - the fixed .data window must not
 * be reached by growing code, and ld says so out loud ("section .data
 * VMA ... overlaps section .text") instead of silently linking a broken
 * image. The symbols below are the contract crt0.S implements.
 *
 * Addresses are absolute: the target is non-PIE and there is no
 * address-space layout to query at run time. */

ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);   /* R + X */
    data PT_LOAD FLAGS(6);   /* R + W, never E */
}

SECTIONS
{
    . = 0x80000000;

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

    .data 0x80010000 : AT(__data_load_start)
    {
        __data_start = .;
        *(.data .data.*)
        /* Small and thread-local data land here too: nothing on this
         * target loads a TLS block, but the sections must not be
         * orphaned into the RX segment. */
        *(.sdata .sdata.* .gnu.linkonce.s.*)
        . = ALIGN(8);
        __data_end = .;
    } :data

    .bss (NOLOAD) :
    {
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.* .gnu.linkonce.sb.*)
        *(COMMON)
        . = ALIGN(8);
        _end = .;
    } :data

    /* 64 KiB of stack, NOLOAD: it occupies address space and memory
     * size only, never file bytes. The stack grows down from
     * _stack_top, which crt0 loads into sp. */
    . = ALIGN(16);
    .stack (NOLOAD) :
    {
        . = . + 0x10000;
        _stack_top = .;
    } :data
}
