/* The single syscall instruction in libgs_c.
 *
 * long __gs_syscall6(long number, long a1, long a2, long a3,
 *                    long a4, long a5, long a6);
 *
 * Arguments arrive in the SysV C registers %rdi, %rsi, %rdx, %rcx, %r8, %r9
 * and leave in the kernel registers %rax, %rdi, %rsi, %rdx, %r10, %r8, %r9.
 */

.section .text
.globl __gs_syscall6
.type __gs_syscall6, @function
__gs_syscall6:
    movq %rdi, %rax             /* syscall number */
    movq %rsi, %rdi             /* a1 */
    movq %rdx, %rsi             /* a2 */
    movq %rcx, %rdx             /* a3 */
    movq %r8, %r10              /* a4 */
    movq %r9, %r8               /* a5 */
    movq 8(%rsp), %r9           /* a6: the first stack argument */
    syscall
    ret                         /* %rax: result or -errno */
.size __gs_syscall6, . - __gs_syscall6

.section .note.GNU-stack,"",@progbits
