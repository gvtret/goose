/* Bare-metal entry point for the riscv32-none target: the qemu "virt"
 * machine places the ELF segments at their physical addresses, there is
 * no kernel and no loader beyond that.
 *
 * The ELF's second LOAD segment carries .data at its load address
 * (__data_load_start, the end of .text) while its virtual address is
 * __data_start (a separate, page-aligned VMA). Nothing copies it there:
 * this stub does, then zeroes .bss, calls main and parks in wfi.
 * Without the copy every initialized global would hold whatever the
 * load image left at its VMA, which link.ld deliberately keeps apart.
 *
 * Only positional, non-PIC code: every address comes from an auipc +
 * addi pair the assembler expands from the symbol. There is no ecall
 * (svc has no equivalent here): a bare target has no kernel ABI.
 *
 * The exit handshake (write 0x5555 to the sifive_test device at
 * 0x100000) belongs to the qemu fixture, not to crt0: the hardware
 * target esp32c3-none has no such device and reuses this stub. */

.section .text.start
.globl _start
.type _start, @function
_start:
    /* SP from the top of the .stack section, forced to 16-byte
     * alignment as the RISC-V psABI requires at every call boundary.
     * sp has no immediate AND, so the address goes through t0. */
    la t0, _stack_top
    andi t0, t0, -16
    mv sp, t0

    /* Copy .data from its load address to its virtual address. A byte
     * loop is enough: the section is tiny and no alignment or tail-size
     * assumption can make it skip a final partial byte. Branch on the
     * unsigned comparison: both addresses are in low RAM, but bgeu is
     * the semantically right test for an address range. */
    la t0, __data_load_start
    la t1, __data_start
    la t2, __data_end
1:
    bgeu t1, t2, 2f
    lbu t3, 0(t0)
    sb t3, 0(t1)
    addi t0, t0, 1
    addi t1, t1, 1
    j 1b
2:
    /* Zero .bss: NOLOAD means the load image holds no bytes for it, so
     * C's zero-initialization contract depends on this loop alone. */
    la t0, __bss_start
    la t1, _end
3:
    bgeu t0, t1, 4f
    sb zero, 0(t0)
    addi t0, t0, 1
    j 3b
4:
    /* A zeroed ra marks the outermost frame: anything that walks the
     * call stack later (a backtrace or a profiler hook) must stop here
     * rather than follow garbage from .bss. */
    li ra, 0
    call main
    /* main returning is a failure on a bare target (there is no exit
     * syscall), so the program stops here forever instead of returning
     * into unmapped memory. wfi only waits for interrupts, which are
     * disabled, so the loop below is what actually spins. */
5:
    wfi
    j 5b
.size _start, . - _start

.section .note.GNU-stack,"",@progbits
