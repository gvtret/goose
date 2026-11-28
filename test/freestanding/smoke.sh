#!/usr/bin/env bash
# CI smoke probe for the aarch64 cross toolchain the freestanding
# harness assumes (src/targets.json facts, probed on the job's own
# runner, not asserted from this machine). The freestanding-aarch64 job
# runs it before any acceptance, and every probe that fails is a failed
# step: a wrong -dumpmachine, a missing or version-less qemu-aarch64, a
# qemu with no static form for the chroot gate, a missing llvm-objdump,
# a rejected -mno-outline-atomics (which the host cc must NOT accept),
# a raw-syscall -nostdlib hello that does not exit 0 under qemu, an
# fchmod (52) whose 0600 newfstatat does not read back, and a chroot
# path that works neither as unshare -r -m -p -f sh -c nor as sudo
# chroot. The chroot probe mirrors exactly how check.py's chroot_run
# picks its route; there is no separate demand on unshare.

set -u

CROSS=aarch64-linux-gnu-gcc
QEMU=qemu-aarch64

fails=0
ok()   { echo "ok: $*"; }
bad()  { echo "FAIL: $*"; fails=$((fails + 1)); }

work=$(mktemp -d /tmp/gs-smoke-XXXXXX) || exit 1
trap 'rm -rf "$work"' EXIT

# 1. The cross compiler and the triple the driver validates with
#    `cc -dumpmachine` (a clang on that name would build x86 objects).
if ! command -v "$CROSS" >/dev/null 2>&1; then
    bad "$CROSS is not installed (gcc-aarch64-linux-gnu)"
else
    triple=$("$CROSS" -dumpmachine 2>/dev/null) || triple=""
    if [ "$triple" = "aarch64-linux-gnu" ]; then
        ok "$CROSS -dumpmachine says aarch64-linux-gnu"
    else
        bad "$CROSS -dumpmachine says '$triple', expected aarch64-linux-gnu"
    fi
fi

# 2. The emulator the harness runs fixtures with: present, prints its
#    version, and a static form exists for the chroot gate (a dynamic
#    emulator cannot load its interpreter inside the empty root).
static_qemu=""
if ! command -v "$QEMU" >/dev/null 2>&1; then
    bad "$QEMU is not installed (qemu-user/qemu-user-static)"
else
    version=$("$QEMU" -version 2>&1 | head -1)
    case "$version" in
        *"$QEMU version"*) ok "-version: $version" ;;
        *) bad "$QEMU -version did not print a version: $version" ;;
    esac
    for candidate in "$QEMU" "$QEMU-static"; do
        path=$(command -v "$candidate" 2>/dev/null) || continue
        if file -L "$path" | grep -q static; then
            static_qemu="$path"
            break
        fi
    done
    if [ -n "$static_qemu" ]; then
        ok "static qemu for the chroot gate: $static_qemu"
    else
        bad "$QEMU and $QEMU-static are both dynamic or absent: the chroot gate needs a static emulator"
    fi
fi

# 3. The disassembler check.py uses for every non-x86 target (GNU
#    objdump is blind to aarch64 on some hosts).
if command -v llvm-objdump >/dev/null 2>&1; then
    ok "llvm-objdump: $(llvm-objdump --version 2>&1 | head -1)"
else
    bad "llvm-objdump is not installed (llvm): the aarch64 disassembly gate cannot fall back to GNU objdump here"
fi

# 4. The target flag that keeps LSE-atomics out of the objects, and the
#    host cc proving the flag really is aarch64-only.
printf 'int main(void) { return 0; }\n' > "$work/probe.c"
if command -v "$CROSS" >/dev/null 2>&1; then
    if "$CROSS" -mno-outline-atomics -c "$work/probe.c" \
            -o "$work/probe.o" 2>"$work/flag.err"; then
        ok "$CROSS accepts -mno-outline-atomics"
    else
        bad "$CROSS rejects -mno-outline-atomics: $(head -1 "$work/flag.err")"
    fi
fi
if command -v cc >/dev/null 2>&1; then
    if cc -mno-outline-atomics -c "$work/probe.c" -o /dev/null 2>/dev/null; then
        bad "host cc accepted -mno-outline-atomics: the flag is not target-specific on this runner"
    else
        ok "host cc rejects -mno-outline-atomics (aarch64-only, as expected)"
    fi
else
    bad "no host cc to prove -mno-outline-atomics is target-specific"
fi

# 5. A raw-syscall program: no libc, no libgs_c (the full aarch64
#    archive is task 7+). _start reads argv[1] as a path and drives the
#    frozen asm-generic numbers: openat 56, fchmod 52 (mode 0600 read
#    back through newfstatat 79 at struct stat offset 16), unlinkat 35,
#    exit_group 94. Exit codes: 1 openat failed, 2 fchmod failed,
#    3 newfstatat failed, 4 the mode did not read back as 0600, 0 ok.
cat > "$work/hello.S" <<'ASM'
    .text
    .global _start
_start:
    ldr     x20, [sp, #16]          /* argv[1]: the probe path (kernel
                                    * stack: argc at [sp], argv from
                                    * [sp+8] up, no indirection) */
    mov     x0, #-100               /* AT_FDCWD */
    mov     x1, x20
    mov     x2, #577                /* O_WRONLY|O_CREAT|O_TRUNC */
    mov     x3, #420                /* 0644 */
    mov     x8, #56                 /* openat */
    svc     #0
    cmp     x0, #0
    b.le    out_open
    mov     x19, x0                 /* fd */
    mov     x0, x19
    mov     x1, #384                /* 0600 */
    mov     x8, #52                 /* fchmod */
    svc     #0
    cmp     x0, #0
    b.lt    out_chmod
    sub     sp, sp, #256            /* struct stat buffer */
    mov     x0, #-100
    mov     x1, x20
    mov     x2, sp
    mov     x3, #0
    mov     x8, #79                 /* newfstatat */
    svc     #0
    cmp     x0, #0
    b.lt    out_stat
    ldr     w9, [sp, #16]           /* st_mode, kernel aarch64 layout */
    and     w9, w9, #0x1ff          /* permission bits only */
    cmp     w9, #384                /* 0600 */
    b.ne    out_mode
    mov     x0, #-100
    mov     x1, x20
    mov     x2, #0
    mov     x8, #35                 /* unlinkat */
    svc     #0
    b       out_ok
out_open:
    mov     x0, #1
    b       out
out_chmod:
    mov     x0, #2
    b       out
out_stat:
    add     sp, sp, #256
    mov     x0, #3
    b       out
out_mode:
    add     sp, sp, #256
    mov     x0, #4
    b       out
out_ok:
    add     sp, sp, #256
    mov     x0, #0
out:
    mov     x8, #94                 /* exit_group */
    svc     #0
ASM

hello_built=0
if command -v "$CROSS" >/dev/null 2>&1 \
        && "$CROSS" -nostdlib -nostartfiles -static -no-pie \
               -Wl,-e,_start -o "$work/hello" "$work/hello.S" \
               2>"$work/build.err"; then
    ok "the -nostdlib hello built with $CROSS"
    hello_built=1
else
    bad "the -nostdlib hello did not build: $(head -1 "$work/build.err" 2>/dev/null)"
fi

# 6. It runs under qemu with exit code 0: every raw syscall above was
#    accepted with the frozen number and the mode came back 0600.
if [ "$hello_built" -eq 1 ] && command -v "$QEMU" >/dev/null 2>&1; then
    "$QEMU" "$work/hello" "$work/hello.bin.tmp"
    rc=$?
    case "$rc" in
        0) ok "hello exits 0 under $QEMU: openat, fchmod 52 visible as 0600 through newfstatat, exit_group 94" ;;
        1) bad "hello: openat(56) failed under $QEMU" ;;
        2) bad "hello: fchmod(52) failed under $QEMU" ;;
        3) bad "hello: newfstatat(79) failed under $QEMU" ;;
        4) bad "hello: the mode did not read back as 0600 under $QEMU" ;;
        *) bad "hello exited $rc under $QEMU" ;;
    esac
fi

# 7. The chroot route check.py will take: the binary and the static
#    emulator alone in the root, run first through unshare -r -m -p -f
#    and, when that is refused, through sudo chroot. One working route
#    is enough; none is a FAIL (this is how check.py picks, not a
#    separate demand on unshare).
if [ "$hello_built" -eq 1 ] && [ -n "$static_qemu" ]; then
    root="$work/root"
    mkdir -p "$root"
    cp "$work/hello" "$root/hello"
    qname=$(basename "$static_qemu")
    cp "$static_qemu" "$root/$qname"
    if unshare -r -m -p -f sh -c '"$@"' -- \
            chroot "$root" "/$qname" /hello /gs-smoke.tmp \
            >/dev/null 2>&1; then
        ok "chroot route: unshare -r -m -p -f sh -c runs the hello under /$qname"
    elif command -v sudo >/dev/null 2>&1 \
            && sudo chroot "$root" "/$qname" /hello /gs-smoke.tmp \
                   >/dev/null 2>&1; then
        ok "chroot route: sudo chroot runs the hello under /$qname (check.py's fallback)"
    else
        bad "no working chroot route: unshare -r -m -p -f and sudo chroot both failed"
    fi
else
    bad "cannot probe the chroot route: the hello build or a static qemu is missing"
fi

if [ "$fails" -ne 0 ]; then
    echo "FAIL: aarch64 smoke: $fails probe(s) failed"
    exit 1
fi
echo "PASS: aarch64 smoke: every toolchain probe answered as the harness expects"
