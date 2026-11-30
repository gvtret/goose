/* Linker script for the bare-metal esp32-none target: the ESP32-D0WD-V3
 * (Xtensa LX6). The map is provisional until Task 4 measures the image
 * with esptool and the bootloader; the design fixes the two windows:
 *
 *   IROM  0x400D0020  flash-mapped code, read + execute
 *   DRAM  0x3FFB0000  .data, .bss and the stack, read + write
 *
 * .literal comes first: l32r only reaches backwards (256 KiB), and a
 * literal that lands after its use fails the link with "l32r: literal
 * placed after use". The assembler emits .literal input sections for the
 * compiler's per-function pools as well as inline pools; collecting them
 * here keeps every pool ahead of the code.
 *
 * Two LOAD segments keep the ELF free of an RWX segment: the RX one
 * carries .literal/.text/.rodata, the RW one .data/.bss/.stack. .data
 * keeps LMA == VMA here: elf2image turns each LOAD segment into an image
 * segment the bootloader copies to its own address, so crt0's copy loop
 * is a no-op. __data_load_start is still defined, and LOADADDR() keeps
 * it honest if a later map splits the load and virtual addresses.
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
    . = 0x400D0020;

    .text : {
        /* The literal pool first, then the entry stub (KEEP survives a
         * --gc-sections link), then every other code section. */
        *(.literal .literal.*)
        KEEP(*(.text.start))
        *(.text .text.*)
    } :text

    .rodata : {
        *(.rodata .rodata.*)
    } :text

    /* DRAM. LMA == VMA: no AT(), so the image segment carries the data
     * at its final address and the bootloader writes it straight to RAM. */
    .data 0x3FFB0000 : {
        __data_start = .;
        *(.data .data.*)
        /* Small and thread-local data land here too: nothing on this
         * target loads a TLS block, but the sections must not be
         * orphaned into the RX segment. */
        *(.sdata .sdata.* .gnu.linkonce.s.*)
        . = ALIGN(8);
        __data_end = .;
    } :data
    __data_load_start = LOADADDR(.data);

    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.* .gnu.linkonce.sb.*)
        *(COMMON)
        . = ALIGN(8);
        _end = .;
    } :data

    /* 64 KiB of stack, NOLOAD: address space and memory size only, never
     * file bytes. It grows down from _stack_top, which crt0 loads. */
    . = ALIGN(16);
    .stack (NOLOAD) : {
        . = . + 0x10000;
        _stack_top = .;
    } :data
}