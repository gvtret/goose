/* fork.S - x86-64 trampoline for fork() via clone(SIGCHLD, 0). */
    .section .text
    .globl __gs_fork
    .type __gs_fork, @function
__gs_fork:
    movl $56, %eax              /* SYS_clone */
    movl $17, %edi              /* SIGCHLD */
    xorl %esi, %esi             /* stack = 0: child shares the parent's */
    xorl %edx, %edx             /* parent_tidptr = 0 */
    xorl %r10d, %r10d           /* tls = 0 */
    xorl %r8d, %r8d             /* child_tidptr = 0 */
    syscall
    testq %rax, %rax
    jz 1f                       /* child path */
    ret                         /* parent: pid or -errno */
1:
    subq $8, %rsp               /* keep the stack 16-byte aligned */
    call __gs_fork_child
    xorl %eax, %eax
    addq $8, %rsp
    ret
    .size __gs_fork, . - __gs_fork

    .section .note.GNU-stack, "", @progbits