#!/usr/bin/env python3
"""Check the per-target ABI surface of the libgs_c headers.

Compiles one probe C file with -fsyntax-only for both targets: the host
cc ($CC honored, as run.py does) for x86-64 and the aarch64-linux
target's default_cc from the generated table for aarch64, each with
-nostdinc plus that compiler's own internal headers and
src/libgs_c/include. There are no aarch64 glibc headers in this
environment (/usr/aarch64-linux-gnu/include is absent), so the probe
must build from the repository headers alone. It asserts, per target:

* the O_DIRECTORY and O_DIRECT values (00200000/00040000 on x86-64,
  040000/0200000 on aarch64);
* the kernel struct stat layout (144 bytes with st_mode at 24 on
  x86-64, 128 bytes with st_mode at 16 on aarch64, st_size at 48 on
  both);
* the kernel struct sigaction layout, identical on both targets: 32
  bytes with flags at 8, restorer at 16 and mask at 24 (measured with
  qemu-aarch64 10.1 on 2026-11-28: the mask at 24 suppresses nested
  delivery, at 16 it is ignored), and jmp_buf with it: 8 slots on
  x86-64, 22 on aarch64. The struct lives in the private header
  src/libgs_c/internal.h, which the probe reaches with -I, and not
  file-local in os/linux/signal.c; the text check in main() pins that;
* the full per-target SYS_* number table (x86-64 from
  asm/unistd_64.h, aarch64 from asm-generic/unistd.h, as frozen in
  the plan's Global Constraints);
* on aarch64 that the names the target does not have (SYS_pause,
  SYS_arch_prctl, SYS_dup2, ...) are not defined at all: left
  ungated they would silently be a different syscall, because number
  34 is mkdirat on aarch64, not pause.

A third probe checks that an unknown architecture reaches the #error
in sys/syscall.h: the host cc must fail to compile a file that only
includes the header once its architecture defines are removed with
-U. A missing compiler is a FAIL, never a skip, and a compiler that
cannot answer -print-file-name=include prints a FAIL line too, not a
traceback.
"""

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

import targets  # noqa: E402  (generated: the cross target's default_cc)

INCLUDE = os.path.join(ROOT, "src", "libgs_c", "include")
LIBGS = os.path.join(ROOT, "src", "libgs_c")

# The host compiler follows run.py: $CC wins, cc is the default. The
# cross compiler is the aarch64-linux profile's default_cc, so the
# probe and the harness can never disagree about which one to run.
HOST_CC = os.environ.get("CC", "cc")
CROSS_CC = targets.TARGETS["aarch64-linux"]["default_cc"]

# x86-64 numbers, asm/unistd_64.h. The values in sys/syscall.h are
# frozen; this table is the independent copy the plan fixes.
X86_SYS = {
    "read": 0, "write": 1, "open": 2, "close": 3, "stat": 4, "fstat": 5,
    "lstat": 6, "lseek": 8, "mmap": 9, "mprotect": 10, "munmap": 11,
    "brk": 12, "rt_sigaction": 13, "rt_sigprocmask": 14, "rt_sigreturn": 15,
    "ioctl": 16, "pread64": 17, "pwrite64": 18, "readv": 19, "writev": 20,
    "access": 21, "sched_yield": 24, "mremap": 25, "madvise": 28, "dup": 32,
    "dup2": 33, "pause": 34, "nanosleep": 35, "getpid": 39, "clone": 56,
    "fork": 57, "execve": 59, "exit": 60, "kill": 62, "uname": 63,
    "fcntl": 72, "fsync": 74, "fdatasync": 75, "truncate": 76,
    "ftruncate": 77, "getcwd": 79, "chdir": 80, "rename": 82, "mkdir": 83,
    "rmdir": 84, "unlink": 87, "symlink": 88, "readlink": 89, "chmod": 90,
    "fchmod": 91, "getrlimit": 97, "getppid": 110, "sigaltstack": 131,
    "arch_prctl": 158, "gettid": 186, "futex": 202,
    "sched_getaffinity": 204, "getdents64": 217, "set_tid_address": 218,
    "clock_gettime": 228, "clock_nanosleep": 230, "exit_group": 231,
    "tgkill": 234, "openat": 257, "mkdirat": 258, "newfstatat": 262,
    "unlinkat": 263, "renameat": 264, "readlinkat": 267, "getrandom": 318,
}

# aarch64 numbers, asm-generic/unistd.h (verified against
# /usr/include/asm-generic/unistd.h on 2026-11-28).
AARCH64_SYS = {
    "getcwd": 17, "dup": 23, "dup3": 24, "fcntl": 25, "ioctl": 29,
    "mkdirat": 34, "unlinkat": 35, "symlinkat": 36, "linkat": 37,
    "renameat": 38, "truncate": 45, "ftruncate": 46, "faccessat": 48,
    "chdir": 49, "fchmod": 52, "fchmodat": 53, "openat": 56, "close": 57,
    "getdents64": 61, "lseek": 62, "read": 63, "write": 64, "readv": 65,
    "writev": 66, "pread64": 67, "pwrite64": 68, "ppoll": 73,
    "readlinkat": 78, "newfstatat": 79, "fstat": 80, "fsync": 82,
    "fdatasync": 83, "exit": 93, "exit_group": 94, "set_tid_address": 96,
    "futex": 98, "set_robust_list": 99, "nanosleep": 101,
    "clock_gettime": 113, "clock_nanosleep": 115, "sched_getaffinity": 123,
    "sched_yield": 124, "kill": 129, "tgkill": 131, "sigaltstack": 132,
    "rt_sigsuspend": 133, "rt_sigaction": 134, "rt_sigprocmask": 135,
    "rt_sigreturn": 139, "uname": 160, "getrlimit": 163, "setrlimit": 164,
    "getpid": 172, "getppid": 173, "gettid": 178, "brk": 214,
    "munmap": 215, "mremap": 216, "clone": 220, "execve": 221, "mmap": 222,
    "mprotect": 226, "madvise": 233, "getrandom": 278,
}

# Legacy path-based or otherwise missing calls: defined for x86-64
# only. SYS_time and SYS_link have never been in the header, so only
# their absence on aarch64 is asserted.
AARCH64_ABSENT = (
    "pause", "arch_prctl", "dup2", "fork", "time", "access", "chmod",
    "open", "stat", "lstat", "mkdir", "rmdir", "unlink", "symlink",
    "readlink", "rename", "link",
)

# Octal literals as written in the kernel headers, for the probe text.
X86_FLAGS = ("00200000", "00040000")     # O_DIRECTORY, O_DIRECT
AARCH64_FLAGS = ("040000", "0200000")


def sys_asserts(table, arch):
    return "".join('_Static_assert(SYS_%s == %d, "SYS_%s on %s");\n'
                   % (name, num, name, arch)
                   for name, num in sorted(table.items()))


def flags_asserts(o_directory, o_direct, arch):
    return ('_Static_assert(O_DIRECTORY == %s, "O_DIRECTORY on %s");\n'
            '_Static_assert(O_DIRECT == %s, "O_DIRECT on %s");\n'
            % (o_directory, arch, o_direct, arch))


def stat_asserts(size, st_mode, arch):
    return ('_Static_assert(sizeof(struct stat) == %d, "struct stat on %s");\n'
            '_Static_assert(offsetof(struct stat, st_size) == 48,'
            ' "st_size on %s");\n'
            '_Static_assert(offsetof(struct stat, st_mode) == %d,'
            ' "st_mode on %s");\n'
            % (size, arch, arch, st_mode, arch))


def sigaction_asserts(arch):
    """The kernel struct sigaction is the same shape on both targets;
    only which of its fields the kernel reads differs (x86-64 follows
    SA_RESTORER, arm64 returns through the kernel's own trampoline)."""
    return ('_Static_assert(sizeof(struct gs_kernel_sigaction) == 32,'
            ' "kernel sigaction on %s");\n'
            '_Static_assert(offsetof(struct gs_kernel_sigaction, flags) == 8,'
            ' "sigaction flags on %s");\n'
            '_Static_assert(offsetof(struct gs_kernel_sigaction,'
            ' restorer) == 16, "sigaction restorer on %s");\n'
            '_Static_assert(offsetof(struct gs_kernel_sigaction, mask) == 24,'
            ' "sigaction mask on %s");\n'
            % (arch, arch, arch, arch))


def jmpbuf_asserts(slots, arch):
    return ('_Static_assert(sizeof(jmp_buf) == %d * 8, "jmp_buf on %s");\n'
            % (slots, arch))


def absent_asserts():
    out = []
    for name in AARCH64_ABSENT:
        out.append("#ifdef SYS_%s\n"
                   '#error "SYS_%s must not exist on aarch64"\n'
                   "#endif\n" % (name, name))
    return "".join(out)


def kernel_struct_decl_text():
    """gs_kernel_sigaction must be declared in the private header, not
    file-local in os/linux/signal.c: the probe compiling against
    <internal.h> proves the first half, this the second. A file-local
    copy would keep the library building and make every offset assert
    here vacuous, so it is refused by name."""
    with open(os.path.join(LIBGS, "os", "linux",
                           "signal.c"), encoding="utf-8") as f:
        if "struct gs_kernel_sigaction {" in f.read():
            raise RuntimeError("struct gs_kernel_sigaction is declared "
                               "file-local in os/linux/signal.c again; it "
                               "belongs in src/libgs_c/internal.h")


def probe_source():
    return (
        "#include <stddef.h>\n"
        "#include <sys/syscall.h>\n"
        "#include <sys/stat.h>\n"
        "#include <fcntl.h>\n"
        "#include <setjmp.h>\n"
        "#include <internal.h>\n"
        "\n"
        "#if defined(__aarch64__)\n"
        + flags_asserts(*AARCH64_FLAGS, "aarch64")
        + stat_asserts(128, 16, "aarch64")
        + sigaction_asserts("aarch64")
        + jmpbuf_asserts(22, "aarch64")
        + sys_asserts(AARCH64_SYS, "aarch64")
        + absent_asserts()
        + "#elif defined(__x86_64__)\n"
        + flags_asserts(*X86_FLAGS, "x86-64")
        + stat_asserts(144, 24, "x86-64")
        + sigaction_asserts("x86-64")
        + jmpbuf_asserts(8, "x86-64")
        + sys_asserts(X86_SYS, "x86-64")
        + "#else\n"
        '#error "abi probe: unknown target"\n'
        "#endif\n"
    )


def probe_compile(cc, path, extra=()):
    """Run <cc> -fsyntax-only on the probe with the compiler's internal
    include plus the repository headers, and nothing else (-nostdinc,
    so a dependency on absent aarch64 glibc headers is impossible)."""
    internal = subprocess.run(
        [cc, "-print-file-name=include"], capture_output=True, text=True)
    if internal.returncode != 0:
        raise RuntimeError("%s -print-file-name=include failed: %s"
                           % (cc, internal.stderr.strip()))
    cmd = [cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsyntax-only",
           "-nostdinc",
           "-isystem", internal.stdout.strip(),
           "-isystem", INCLUDE,
           "-I", LIBGS] + list(extra) + [path]
    return subprocess.run(cmd, capture_output=True, text=True)


def main():
    work = tempfile.mkdtemp(prefix="gs-abi-")
    try:
        try:
            kernel_struct_decl_text()
        except RuntimeError as e:
            print("FAIL: %s" % e, file=sys.stderr)
            return 1
        probe = os.path.join(work, "abi.c")
        with open(probe, "w", encoding="utf-8") as f:
            f.write(probe_source())
        bare = os.path.join(work, "bare.c")
        with open(bare, "w", encoding="utf-8") as f:
            f.write("#include <sys/syscall.h>\n")

        # (a) The host x86-64 target: today's values, unchanged.
        try:
            r = probe_compile(HOST_CC, probe)
        except (RuntimeError, FileNotFoundError) as e:
            print("FAIL: %s" % e, file=sys.stderr)
            return 1
        if r.returncode != 0:
            print("FAIL: x86-64 ABI probe does not compile:\n%s"
                  % r.stderr, file=sys.stderr)
            return 1
        print("PASS abi: x86-64 O_DIRECTORY/O_DIRECT, 144-byte struct stat, "
              "32-byte kernel sigaction with mask at 24, 8-slot jmp_buf, "
              "%d SYS_* numbers" % len(X86_SYS))

        # (b) The aarch64 target: repository headers must compile and
        # carry the asm-generic/unistd.h numbers and the 128-byte
        # struct stat; the missing legacy names must be absent.
        try:
            r = probe_compile(CROSS_CC, probe)
        except FileNotFoundError:
            print("FAIL: " + CROSS_CC + " is not installed (the ABI "
                  "probe fails, it is never skipped)", file=sys.stderr)
            return 1
        except RuntimeError as e:
            print("FAIL: %s" % e, file=sys.stderr)
            return 1
        if r.returncode != 0:
            print("FAIL: aarch64 ABI probe does not compile:\n%s"
                  % r.stderr, file=sys.stderr)
            return 1
        print("PASS abi: aarch64 O_DIRECTORY/O_DIRECT, 128-byte struct stat "
              "with st_mode at 16, 32-byte kernel sigaction with mask at 24, "
              "22-slot jmp_buf, %d SYS_* numbers, %d legacy names absent"
              % (len(AARCH64_SYS), len(AARCH64_ABSENT)))

        # (c) An unknown architecture must hit the #error in the header,
        # not fall through to an empty table: strip the architecture
        # defines from the host compiler and include only the header.
        try:
            r = probe_compile(HOST_CC, bare, extra=("-U__x86_64__",
                                                 "-U__aarch64__"))
        except (RuntimeError, FileNotFoundError) as e:
            print("FAIL: %s" % e, file=sys.stderr)
            return 1
        if r.returncode == 0:
            print("FAIL: sys/syscall.h compiled on an unknown architecture "
                  "without an #error", file=sys.stderr)
            return 1
        if "unknown architecture" not in r.stderr:
            print("FAIL: the unknown-arch rejection is not the header "
                  "#error:\n%s" % r.stderr, file=sys.stderr)
            return 1
        print("PASS abi: unknown architecture reaches the #error in "
              "sys/syscall.h")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
