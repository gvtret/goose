/* Process entry point: unpack the initial stack and hand over to C.
 *
 * The kernel enters with %rsp pointing at argc, followed by argv[], a NULL
 * terminator, envp[], a NULL terminator and then the auxiliary vector.
 */

.section .text
.globl _start
.type _start, @function
_start:
    xorl %ebp, %ebp
    movq (%rsp), %rdi           /* argc */
    leaq 8(%rsp), %rsi          /* argv */
    leaq 16(%rsp,%rdi,8), %rdx  /* envp, just past argv[argc] = NULL */
    movq %rdx, %rax
1:
    cmpq $0, (%rax)             /* walk envp to its NULL terminator */
    je 2f
    addq $8, %rax
    jmp 1b
2:
    leaq 8(%rax), %r8           /* auxv: the fifth argument */
    movq %rsp, %rcx             /* initial stack top: the fourth argument */
    andq $-16, %rsp             /* align the stack for the call */
    call __gs_start_c
    ud2                         /* __gs_start_c never returns */
.size _start, . - _start

.section .note.GNU-stack,"",@progbits
