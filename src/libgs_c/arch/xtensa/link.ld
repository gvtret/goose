/* Linker script for the bare-metal esp32-none target: the ESP32-D0WD-V3
 * (Xtensa LX6). The map is provisional until Task 4 measures the image
 * with esptool and the bootloader; the design fixes three windows:
 *
 *   IROM  0x400D0020  flash-mapped code and literal pool, read + execute
 *   DROM  0x3F400020  flash-mapped .rodata, read only
 *   DRAM  0x3FFB0000  .data, .bss and the stack, read + write
 *
 * .rodata must live in DROM, not IROM: the ESP32 instruction window
 * supports data accesses only as aligned 32-bit words
 * (XCHAL_HAVE_IMEM_LOADSTORE is 1, so l32r and l32i work), while byte
 * and halfword accesses are not possible there. String literals and
 * byte tables are read with l8ui through the data bus, so they belong
 * in DROM. ESP-IDF therefore aliases its default rodata segment to
 * drom0_0_seg at 0x3F400020. The literal pool is different: l32r fetches
 * it through the instruction path, so it stays in IROM next to the code.
 *
 * .literal comes first in IROM: l32r only reaches backwards (256 KiB),
 * and a literal that lands after its use fails the link with "l32r:
 * literal placed after use". The assembler emits .literal input sections
 * for the compiler's per-function pools as well as inline pools;
 * collecting them here keeps every pool ahead of the code.
 *
 * Three LOAD segments keep the ELF free of an RWX segment: RX carries
 * .literal/.text, R carries .rodata, RW carries .data/.bss/.stack. .data
 * keeps LMA == VMA here: elf2image turns each LOAD segment into an image
 * segment the bootloader maps (DROM/IROM) or copies (DRAM) at its own
 * address, so crt0's copy loop is a no-op. __data_load_start is still
 * defined, and LOADADDR() keeps it honest if a later map splits the load
 * and virtual addresses inside RAM.
 *
 * Addresses are absolute: the target is non-PIE and there is no
 * address-space layout to query at run time. */

ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);    /* R + X */
    rodata PT_LOAD FLAGS(4);  /* R, never W or X */
    data PT_LOAD FLAGS(6);    /* R + W, never E */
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

    /* Read-only data on the data bus. The fixed start matches the
     * ESP-IDF drom0_0_seg map; esptool aligns the segment so that its
     * in-image offset has the same low 16 bits as the virtual address,
     * which is what the cache mapping needs. */
    .rodata 0x3F400020 : {
        /* The ESP-IDF bootloader reads esp_app_desc_t from the first
         * bytes of the DROM segment (crt0.o emits it); KEEP survives
         * --gc-sections because no C symbol references it. */
        KEEP(*(.app_desc))
        *(.rodata .rodata.* .gnu.linkonce.r.*)
    } :rodata

    /* DRAM. LMA == VMA: no AT(), so the image segment carries the data
     * at its final address and the bootloader writes it straight to RAM. */
    .data 0x3FFB0000 : {
        __data_start = .;
        *(.data .data.*)
        /* Small data lands here too, so it is not orphaned into the RX
         * segment. TLS is not supported: there is no runtime that sets
         * a thread pointer or allocates a TLS block, so .tdata/.tbss are
         * collected into their own empty output sections below and the
         * ASSERT there fails the link when an object brings TLS. Leaving
         * them uncollected would let the linker orphan a writable block
         * into IROM, where it cannot be written at run time. */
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

    /* TLS has no runtime on this target. The two output sections exist
     * only to give the linker a defined place for TLS input, so the
     * ASSERT below can turn a TLS-using object into a link error instead
     * of a silent orphan in IROM. */
    .tdata : {
        *(.tdata .tdata.*)
    } :data
    .tbss (NOLOAD) : {
        *(.tbss .tbss.*)
    } :data
    ASSERT(SIZEOF(.tdata) == 0 && SIZEOF(.tbss) == 0,
        "esp32-none has no TLS runtime: .tdata/.tbss must stay empty")

    /* 64 KiB of stack, NOLOAD: address space and memory size only, never
     * file bytes. It grows down from _stack_top, which crt0 loads. */
    . = ALIGN(16);
    .stack (NOLOAD) : {
        . = . + 0x10000;
        _stack_top = .;
    } :data
}
