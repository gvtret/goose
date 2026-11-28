/* The thread bootstrap: clone returns in the parent and in the child at
 * the same instruction, so the C caller cannot invoke the start routine
 * itself. The child runs on the stack the kernel installed from
 * tcb->stack_hi (SP is already set there and 16-byte aligned, x0 is 0:
 * no `mov sp, x0`), with CLONE_SETTLS having loaded the mapping base
 * into tpidr_el0. It calls fn(arg), keeps the value in TCB->result and
 * leaves through pthread_exit, which ends the thread with SYS_exit (93)
 * rather than exit_group.
 *
 * long __gs_thread_start(void *(*fn)(void *), void *arg, void *tcb,
 *                        int flags);
 *
 * x0 = fn, x1 = arg, x2 = tcb, x3 = flags. Values the child still needs
 * travel in callee-saved registers, which syscall leaves intact:
 * x19 = fn, x20 = arg, x21 = tcb.
 *
 * The clone argument order differs from x86-64 and is fixed here:
 * (flags, stack, parent_tid, tls, child_tid), with the TLS pointer in
 * x3 (aarch64 takes the variant-1 thread pointer, not the TCB) and the
 * same &tcb->ctid word in x2 and x4 (SETTID and CLEARTID). Field offsets
 * are the ones tcb.h pins by _Static_assert: tls_block at 8, stack_hi at
 * 24, ctid at 32, result at 40.
 */

.section .text
.globl __gs_thread_start
.type __gs_thread_start, @function
__gs_thread_start:
    stp x29, x30, [sp, #-64]!     /* 64 keeps SP 16-byte aligned */
    stp x19, x20, [sp, #16]
    stp x21, x22, [sp, #32]
    mov x19, x0                   /* fn */
    mov x20, x1                   /* arg */
    mov x21, x2                   /* tcb */
    mov x22, x3                   /* clone flags */
    ldr x1, [x21, #24]            /* the child's stack: tcb->stack_hi */
    add x2, x21, #32              /* PARENT_SETTID: written before return */
    ldr x3, [x21, #8]             /* CLONE_SETTLS: the thread pointer */
    add x4, x21, #32              /* CHILD_SETTID and CHILD_CLEARTID */
    mov x0, x22                   /* flags */
    mov x8, #220                  /* SYS_clone */
    svc #0
    cbnz x0, 1f                   /* the parent: tid or the kernel's -errno */
    /* The child: x0 is 0, SP and tpidr_el0 are the kernel's. The saved
     * registers survive the calls below (AAPCS64 callee-saved). */
    mov x0, x20                   /* fn(arg) */
    blr x19
    str x0, [x21, #40]            /* tcb->result */
    bl pthread_exit
    mov x8, #93                   /* SYS_exit: pthread_exit does not return */
    svc #0
1:
    ldp x21, x22, [sp, #32]
    ldp x19, x20, [sp, #16]
    ldp x29, x30, [sp], #64
    ret
.size __gs_thread_start, . - __gs_thread_start

.section .note.GNU-stack,"",@progbits
