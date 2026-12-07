/* fork.S - aarch64 trampoline for fork() via clone(SIGCHLD, 0). */
    .section .text
    .globl __gs_fork
    .type __gs_fork, @function
__gs_fork:
    mov x0, #17                 /* SIGCHLD */
    mov x1, #0                  /* stack = 0: child shares the parent's */
    mov x2, #0                  /* parent_tidptr = 0 */
    mov x3, #0                  /* tls = 0 */
    mov x4, #0                  /* child_tidptr = 0 */
    mov x8, #220                /* SYS_clone */
    svc #0
    cbnz x0, 1f                 /* parent: pid or -errno */
    /* child: save LR so __gs_fork_child can return to us and we still
     * return to fork's caller. */
    stp x29, x30, [sp, #-16]!
    bl __gs_fork_child          /* child continuation */
    mov x0, #0
    ldp x29, x30, [sp], #16
1:
    ret
    .size __gs_fork, . - __gs_fork

    .section .note.GNU-stack, "", @progbits
