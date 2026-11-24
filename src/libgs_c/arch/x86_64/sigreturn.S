/* The kernel's return trampoline for a signal handler: rt_sigreturn. */

.section .text
.globl __gs_restore_rt
.type __gs_restore_rt, @function
__gs_restore_rt:
    movq $15, %rax
    syscall
.size __gs_restore_rt, . - __gs_restore_rt

.section .note.GNU-stack,"",@progbits
