/* _setjmp and _longjmp of the x86_64-windows target (design S8 3.1):
 * the win64 callee-saved set is wider than SysV: rbx, rbp, rdi, rsi,
 * r12-r15, rsp, rip and xmm6-15. The calling convention is win64: the
 * buffer arrives in rcx, the value argument in edx, the result in eax
 * (crt0.S carries the same syntax note: mingw as defaults to AT&T, the
 * file keeps it like the x86_64 ELF setjmp it was derived from).
 * jmp_buf layout = include/setjmp.h: 0 rbx, 8 rbp, 16 rdi, 24 rsi,
 * 32-63 r12-r15, 64 rsp, 72 rip, 80-239 xmm6-15 (ten 128-bit values,
 * movdqu, the buffer is only 8-byte aligned). Signal masks do not
 * exist in S8.
 *
 * The COFF assembler of mingw binutils takes no .type/.size (they are
 * ELF pseudo-ops: .type outside .def/.endef is a warning, the symbol
 * name after it the junk error) and no .note.GNU-stack section (the
 * dash in the name is junk to it) - none of them appear below.
 */

.section .text
.globl _setjmp
_setjmp:
    movq %rbx, 0(%rcx)
    movq %rbp, 8(%rcx)
    movq %rdi, 16(%rcx)
    movq %rsi, 24(%rcx)
    movq %r12, 32(%rcx)
    movq %r13, 40(%rcx)
    movq %r14, 48(%rcx)
    movq %r15, 56(%rcx)
    leaq 8(%rsp), %rax
    movq %rax, 64(%rcx)
    movq (%rsp), %rax
    movq %rax, 72(%rcx)
    movdqu %xmm6, 80(%rcx)
    movdqu %xmm7, 96(%rcx)
    movdqu %xmm8, 112(%rcx)
    movdqu %xmm9, 128(%rcx)
    movdqu %xmm10, 144(%rcx)
    movdqu %xmm11, 160(%rcx)
    movdqu %xmm12, 176(%rcx)
    movdqu %xmm13, 192(%rcx)
    movdqu %xmm14, 208(%rcx)
    movdqu %xmm15, 224(%rcx)
    xorl %eax, %eax
    ret

.globl _longjmp
_longjmp:
    /* The return value first: eax carries it through the restore. */
    movl %edx, %eax
    testl %eax, %eax
    jne 1f
    movl $1, %eax
1:
    /* Every load still reads through rcx (the buffer pointer); rip
     * lands in rdx and the saved rsp in the stack pointer itself, so
     * the final jmp needs no buffer access anymore. */
    movq 0(%rcx), %rbx
    movq 8(%rcx), %rbp
    movq 16(%rcx), %rdi
    movq 24(%rcx), %rsi
    movq 32(%rcx), %r12
    movq 40(%rcx), %r13
    movq 48(%rcx), %r14
    movq 56(%rcx), %r15
    movq 72(%rcx), %rdx
    movdqu 80(%rcx), %xmm6
    movdqu 96(%rcx), %xmm7
    movdqu 112(%rcx), %xmm8
    movdqu 128(%rcx), %xmm9
    movdqu 144(%rcx), %xmm10
    movdqu 160(%rcx), %xmm11
    movdqu 176(%rcx), %xmm12
    movdqu 192(%rcx), %xmm13
    movdqu 208(%rcx), %xmm14
    movdqu 224(%rcx), %xmm15
    movq 64(%rcx), %rsp
    jmp *%rdx
