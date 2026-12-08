/* The PE entry point of the x86_64-windows target and the stack probe
 * gcc's large frames call (design S8 4.2, spike Task 1).
 *
 * mingw as defaults to AT&T syntax; the file is written in Intel syntax
 * per the plan ("operand size mismatch for sub" without the directive).
 * The PE loader starts the main thread with rsp % 16 == 8 (measured in
 * the Task 1 spike, both Wine and real Windows), so subtracting 0x28
 * leaves rsp 16-byte aligned at every call below, as win64 ABI wants.
 */
    .intel_syntax noprefix
    .text

    .globl _start
_start:
    /* 32 bytes of shadow space for the two calls plus 8 bytes that
     * carry argc across them. No arguments arrive at a PE entry: the
     * command line comes from GetCommandLineW (argv.c). */
    sub     rsp, 0x28
    lea     rcx, [rsp+0x20]
    call    gs_windows_argv_get      /* rax = argv, argc stored */
    mov     rdx, rax                 /* main(argc, argv): rdx = argv */
    mov     rcx, [rsp+0x20]          /* rcx = argc */
    call    main
    mov     ecx, eax                 /* exit(ret) */
    call    exit
    ud2                              /* exit never returns */

/* ___chkstk_ms: gcc emits `mov eax, <size>; call ___chkstk_ms;
 * sub rsp, rax` before a frame larger than one page (and for alloca).
 * The caller subtracts the size itself, so this routine only has to
 * touch every page between the current stack pointer and the one the
 * caller is about to allocate, one page at a time, so the guard-page
 * walk commits the stack in order (spike Task 1: without it, any
 * frame over 4 KiB fails to link or dies on the guard page).
 * Preserves rax (the caller reuses it) and rcx (saved); clobbers r10
 * only, which win64 ABI leaves volatile. */
    .globl ___chkstk_ms
___chkstk_ms:
    push    rcx
    push    rax
    /* Depth below our rsp that must be touched: the caller's rsp sits
     * 24 bytes above ours (return address + the two saves), and its
     * frame spans `size` bytes below that. */
    mov     rcx, rax
    sub     rcx, 24
    jbe     .Lchkstk_done            /* size <= 24: nothing to commit */
    mov     r10, rsp
.Lchkstk_loop:
    sub     r10, 0x1000
    test    [r10], r10               /* one read per page: commits it */
    sub     rcx, 0x1000
    ja      .Lchkstk_loop
.Lchkstk_done:
    pop     rax
    pop     rcx
    ret
