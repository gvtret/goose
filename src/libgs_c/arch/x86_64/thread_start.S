/* The thread bootstrap: clone returns in the parent and in the child at
 * the same instruction, so the C caller cannot invoke the start routine
 * itself. The child path builds a SysV frame on the worker's stack, runs
 * fn(arg), keeps the value in TCB->result and leaves through pthread_exit,
 * which ends the thread with SYS_exit (60) rather than exit_group.
 *
 * long __gs_thread_start(void *(*fn)(void *), void *arg, void *tcb,
 *                        int flags);
 *
 * %rdi = fn, %rsi = arg, %rdx = tcb, %rcx = flags. Values the child still
 * needs travel in callee-saved registers, which syscall leaves intact:
 * %r12 = fn, %r13 = arg, %r14 = tcb. The kernel clears %rax in the child.
 */

.section .text
.globl __gs_thread_start
.type __gs_thread_start, @function
__gs_thread_start:
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rdi, %r12             /* fn */
    movq %rsi, %r13             /* arg */
    movq %rdx, %r14             /* tcb */
    movq %rcx, %r15             /* clone flags */
    movq 24(%r14), %rsi         /* the child's stack: tcb->stack_hi */
    leaq 32(%r14), %r10         /* tcb->ctid for SETTID and CLEARTID */
    leaq 32(%r14), %rdx         /* PARENT_SETTID: written before clone returns */
    movq %r14, %r8              /* CLONE_SETTLS: fs base is the TCB */
    movq %r15, %rdi             /* flags */
    movl $56, %eax              /* SYS_clone */
    syscall
    testq %rax, %rax
    jz 1f                       /* the child continues below */
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    ret                         /* %rax: the tid, or the kernel's -errno */
1:
    movq 24(%r14), %rsp         /* a clean stack, 16-byte aligned */
    movq %r13, %rdi             /* fn(arg) */
    call *%r12
    movq %rax, 40(%r14)         /* tcb->result */
    movq %rax, %rdi             /* pthread_exit(retval) */
    call pthread_exit
    ud2                         /* pthread_exit does not return */
.size __gs_thread_start, . - __gs_thread_start

.section .note.GNU-stack,"",@progbits
