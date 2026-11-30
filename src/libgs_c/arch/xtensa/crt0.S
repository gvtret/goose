/* Bare-metal entry point for the esp32-none target: the ESP32-D0WD-V3
 * (Xtensa LX6) runs code from the flash-mapped IROM range (0x400D0020,
 * link.ld), reads .rodata from flash-mapped DROM (0x3F400020), and keeps
 * .data, .bss and the stack in DRAM (0x3FFB0000). The ROM loads a
 * second-stage image at 0x1000; the bootloader maps the flash segments
 * and copies the DRAM segment to its own address.
 *
 * The call0 ABI keeps the return address in a0 and manages no register
 * windows, so a bare entry point needs no window setup and no WINDOWBASE
 * state. Only positional, non-PIC code: every address is a literal-pool
 * entry the linker resolves at link time.
 *
 * The literal pool is mandatory with -mtext-section-literals: l32r only
 * reaches backwards (256 KiB), and a literal that lands after its l32r
 * fails the link with "l32r: literal placed after use". link.ld puts
 * every .literal input section at the start of the IROM section, and
 * this stub keeps its own pool ahead of the code behind a jump.
 *
 * No ROM calls and no syscall: a bare target has no OS ABI to call.
 *
 * The file also carries esp_app_desc_t. The ESP-IDF second-stage
 * bootloader (measured on 2026-11-30, IDF 6.3) rejects an app image
 * whose first segment is shorter than the 256-byte descriptor, and it
 * requires the descriptor's magic word at the first byte of the DROM
 * segment. Its fields are reserved in the bare image: version "s6",
 * project "libgs_c", an all-zero ELF hash (secure boot is off), the
 * 64 KiB MMU page (log2 16) and DIO flash mode. link.ld places
 * .app_desc first in .rodata, so every esp32-none image starts with
 * the descriptor and remains bootable. */

    /* esp_app_desc_t, 256 bytes, byte-for-byte the layout in
     * esp_app_format/include/esp_app_desc.h. Do not reorder: the
     * bootloader reads magic_word at offset 0 and the page-size byte at
     * its fixed offset. */
    .section .app_desc,"a",@progbits
    .align 4
gs_esp32_app_desc:
    .long 0xABCD5432            /* magic_word */
    .long 0                     /* secure_version */
    .long 0, 0                  /* reserv1 */
    .ascii "s6\0"               /* version[32] */
    .fill 29, 1, 0
    .ascii "libgs_c\0"          /* project_name[32] */
    .fill 24, 1, 0
    .ascii "00:00:00\0"         /* time[16] */
    .fill 7, 1, 0
    .ascii "Nov 30 2026\0"      /* date[16] */
    .fill 4, 1, 0
    .ascii "esp-idf\0"          /* idf_ver[32] */
    .fill 24, 1, 0
    .fill 32, 1, 0              /* app_elf_sha256 */
    .short 0                    /* min_efuse_blk_rev_full */
    .short 0xffff               /* max_efuse_blk_rev_full */
    .byte 16                    /* mmu_page_size: log2(64 KiB) */
    .byte 2                     /* spi_flash_mode: DIO */
    .fill 2, 1, 0               /* reserv3 */
    .fill 72, 1, 0              /* reserv2[18] */

    /* link.ld KEEPs .text.start first in the IROM output section, so the
     * entry stub keeps its place whatever order the objects are linked. */
    .section .text.start,"ax",@progbits
    .align 4
    .globl _start
    .type _start, @function
_start:
    /* Jump over the literal pool: the .literal entries must precede the
     * l32r instructions that read them, so _start is not the first byte
     * of the section; the ELF's e_entry (and ENTRY(_start)) still point
     * here and that is all a loader needs. */
    j .Lbody
    .literal_position
    .literal .Lstack, _stack_top
    .literal .Ldata_load, __data_load_start
    .literal .Ldata_start, __data_start
    .literal .Ldata_end, __data_end
    .literal .Lbss_start, __bss_start
    .literal .Lbss_end, _end
.Lbody:
    /* Mask interrupts before touching any state: the bootloader may
     * leave PS.INTLEVEL below 15, and VECBASE points at a vector table
     * this image does not provide, so an interrupt taken now would jump
     * into unmapped memory. Level 15 is the architectural maximum; the
     * old PS lands in a2 and is not needed. A program that wants
     * interrupts lowers the level itself once its vectors exist. */
    rsil a2, 15

    /* SP from the top of the .stack section, forced to 16-byte
     * alignment as the call0 ABI requires at every call boundary. A
     * register holds the mask: Xtensa has no immediate AND. */
    l32r a1, .Lstack
    movi a2, -16
    and a1, a1, a2

    /* Copy .data from its load address to its virtual address. On this
     * target the linker keeps LMA == VMA (elf2image copies the DRAM
     * segment itself), so the loop moves each byte onto itself; it stays
     * because the same stub shape serves a map that splits the load and
     * virtual addresses inside RAM. It never runs from flash: the .data
     * bytes are already in DRAM by the time crt0 executes. A byte loop
     * is enough: the section is tiny and no alignment or tail-size
     * assumption can make it skip a final partial byte. bgeu is the
     * semantically right test for two addresses. */
    l32r a2, .Ldata_load
    l32r a3, .Ldata_start
    l32r a4, .Ldata_end
1:
    bgeu a3, a4, 2f
    l8ui a5, a2, 0
    s8i a5, a3, 0
    addi a2, a2, 1
    addi a3, a3, 1
    j 1b
2:
    /* Zero .bss: NOLOAD means the image holds no bytes for it, so C's
     * zero-initialization contract depends on this loop alone. a0 is
     * free here and doubles as the zero constant. */
    l32r a2, .Lbss_start
    l32r a3, .Lbss_end
    movi a0, 0
3:
    bgeu a2, a3, 4f
    s8i a0, a2, 0
    addi a2, a2, 1
    j 3b
4:
    /* Enable the LX6 FPU (coprocessor 0): sqrtf returns its float
     * through the FP register file (lsi f0 / rfr a2), which raises a
     * coprocessor exception while CP0 is disabled. rsync makes the
     * CPENABLE write visible before the first coprocessor instruction
     * (the same sequence the ESP-IDF context switch uses). */
    movi a2, 1
    wsr a2, cpenable
    rsync

    call0 main
    /* main returning is a failure on a bare target (there is no exit
     * syscall), so the program stops here forever instead of returning
     * into unmapped memory. */
5:
    j 5b
    .size _start, . - _start

    .section .note.GNU-stack,"",@progbits
