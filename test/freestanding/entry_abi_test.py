#!/usr/bin/env python3
"""Run the aarch64 entry point and syscall ABI against the built target.

Task 7 owns src/libgs_c/arch/aarch64/crt0.S and arch/aarch64/syscall.S.
Since task 8 the stage archive also defines __gs_tls_init (thread/tls.c)
and fflush (stdio/file.c through core/lock.h), so the probe links the
whole real entry path: crt0 unpacks the initial stack, __gs_start_c
installs the thread pointer through the real __gs_tls_init, and exit
flushes through the real fflush. The probe must never define a library
symbol of its own: a shim passed on the link line wins over the archive
member that defines the same name WITHOUT a duplicate-symbol error (the
member is simply never extracted), so a leftover definition would
silently turn this probe back into a test of the fake. Task 7 carried
exactly such shims for __gs_tls_init and fflush; they are gone, and the
thread-pointer contract below is what proves the archive version ran.

What running the probe proves:

* crt0 unpacked argc, argv and envp from the kernel's initial stack, and
  found the auxiliary vector after envp's NULL terminator - sysconf's
  AT_PAGESZ is the second proof that the vector is the real one;
* the real __gs_tls_init installed the thread pointer: the kernel leaves
  tpidr_el0 zero at _start, so a nonzero TP at main entry that carries
  the TCB in its first word, points its tls_block field back at itself
  and makes a .tdata seed readable at the linked offset can only come
  from the library;
* the sixth argument of __gs_syscall6 arrives in x6 and is moved to x5:
  mmap with offset 0 and mmap with offset 4096 both succeed, and both
  break when `mov x5, x6` is removed from syscall.S, because x5 then
  keeps a5 = -1 and -1 is not a page-aligned offset. (mmap rejecting an
  unaligned offset proves nothing by itself: the same -1 fails it with
  the shift intact, so that check is listed as a contract, not as the
  shift's evidence);
* the -errno contract: close(-1) returns -9 raw and leaves errno alone,
  while the library's wrappers turn -errno into -1 plus errno;
* write, read, close, open and getrlimit through the archive, and
  exit_group carrying main's return value (a second run expects rc 7).

What running it cannot prove, and is therefore pinned statically:

* SP alignment. The kernel enters with SP already 16-byte aligned, so
  deleting the mask from crt0.S leaves the probe green; the disassembly
  of crt0.o has to show `and x9, x9, #-16` and `mov sp, x9` after
  `mov x3, sp` and before the relocated `bl __gs_start_c`, and
  arch/aarch64/crt0.S has to carry the same steps, in the same order, as
  arch/x86_64/crt0.S;
* the stack_top value itself. Its consumer is __gs_tls_init, which
  stores it into the TCB, but the probe cannot reconstruct the initial
  SP from inside main; what the disassembly assert pins is that crt0
  passes the SP it found on entry, before it aligns, and thread/tls.c
  is reviewed for the field it writes.

Nothing skips. A missing cross compiler, qemu, llvm-objdump, readelf or
nm, or a build tree without the target's artifacts, is a FAIL.
--lib-dir <dir> takes crt0.o and libgs_c.a from somewhere else than the
build tree; the mutation runs in the task report use it.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

import run as fixture_run  # noqa: E402  (cc_for, flags_for, include_flags,
                           # qemu_prefix, elf_machine_ok)
import targets  # noqa: E402  (generated: TARGETS, libc_dir)

TARGET = "aarch64-linux"

# The names the probe reports, in the order it checks them. A name that
# never appears means the probe stopped early: that is a failure too.
CHECKS = [
    "argc is four",
    "argv[1] is one",
    "argv[2] is two",
    "argv[3] is three",
    "argv[argc] is NULL",
    "environ holds the marker",
    "auxv AT_PAGESZ is 4096",
    "auxv AT_PHNUM is positive",
    "auxv ends in AT_NULL",
    "sysconf reads AT_PAGESZ from auxv",
    "the installed thread pointer carries TCB and image",
    "mmap with offset 0 in x6 maps",
    "mmap with offset 4096 in x6 maps",
    "mmap rejects an unaligned offset",
    "close(-1) returns -EBADF raw",
    "the raw call leaves errno alone",
    "getpid is positive",
    "syscall(SYS_getpid) is positive",
    "write returns the length",
    "write of zero bytes returns 0",
    "open of a missing path is ENOENT",
    "read on a bad fd is EBADF",
    "close on a bad fd is EBADF",
    "getrlimit reports the stack",
]

PROBE_C = r'''
/* Written by test/freestanding/entry_abi_test.py: one "ok <name>" or
 * "not-ok <name>" line per contract, exit 0 only if all of them hold.
 */

#include <errno.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#define GS_AT_PHNUM 5
#define GS_AT_PAGESZ 6

extern long __gs_syscall6(long n, long a1, long a2, long a3, long a4,
                          long a5, long a6);
extern char **environ;
extern unsigned long *__gs_auxv;

static int failures;

static void emit(const char *s) {
    unsigned long n = 0;

    while (s[n] != '\0') {
        n++;
    }
    if (write(1, s, n) != (long)n) {
        failures++;
    }
}

static void check(const char *name, int passed) {
    emit(passed ? "ok " : "not-ok ");
    emit(name);
    emit("\n");
    if (!passed) {
        failures++;
    }
}

static int str_eq(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* The thread pointer. The kernel leaves tpidr_el0 zero at _start, so the
 * only way it is set when main begins is the archive's __gs_tls_init;
 * the contract below reads what that install left behind, never a value
 * this probe sets itself (the old temporary shim needed exactly that
 * cheat, and is gone with it). */
static unsigned long get_tp(void) {
    unsigned long v;

    __asm__ __volatile__("mrs %0, tpidr_el0" : "=r"(v));
    return v;
}

/* A .tdata-bound initializer: the linked code reads it at
 * TP + R + st_value (R = max(p_align, 16)), so it is visible only if
 * the real __gs_tls_init put the image under that exact gap. */
static __thread long tdata_seed = 0x6b1aL;

int main(int argc, char **argv) {
    unsigned long *av = __gs_auxv;
    struct rlimit limit;
    char **entry;
    long handle;
    int saw_pagesz = 0;
    int saw_phnum = 0;
    int saw_at_null = 0;
    int saw_marker = 0;
    int i;

    /* exit() -> _exit() -> exit_group(code): the second run expects 7. */
    if (argc == 2 && str_eq(argv[1], "code7")) {
        return 7;
    }

    check("argc is four", argc == 4);
    check("argv[1] is one", argv[1] != 0 && str_eq(argv[1], "one"));
    check("argv[2] is two", argv[2] != 0 && str_eq(argv[2], "two"));
    check("argv[3] is three", argv[3] != 0 && str_eq(argv[3], "three"));
    check("argv[argc] is NULL", argv[argc] == 0);

    for (entry = environ; *entry != 0; entry++) {
        if (str_eq(*entry, "GS_PROBE_ENV=42")) {
            saw_marker = 1;
        }
    }
    check("environ holds the marker", saw_marker);

    /* Only the slot right after envp's NULL terminator can yield a
     * vector with these pairs in it. */
    for (i = 0; i < 64 && av[2 * i] != 0; i++) {
        if (av[2 * i] == GS_AT_PAGESZ && av[2 * i + 1] == 4096) {
            saw_pagesz = 1;
        }
        if (av[2 * i] == GS_AT_PHNUM && av[2 * i + 1] > 0) {
            saw_phnum = 1;
        }
    }
    saw_at_null = i < 64 && av[2 * i] == 0;
    check("auxv AT_PAGESZ is 4096", saw_pagesz);
    check("auxv AT_PHNUM is positive", saw_phnum);
    check("auxv ends in AT_NULL", saw_at_null);
    check("sysconf reads AT_PAGESZ from auxv",
          sysconf(_SC_PAGESIZE) == 4096);

    /* Replaces the old "tpidr_el0 is 0 at entry": with the real
     * __gs_tls_init in the archive, main must find the installed thread
     * pointer. TP is the mapping base, so it is at least 16-byte
     * aligned; its first word names the TCB above the gap; the TCB's
     * tls_block field (offset 8, pinned by tcb.h's _Static_assert)
     * points back at the base; and the .tdata seed survives at the
     * offset the linker computes. A shadowing shim leaves tp zero and
     * fails the first clause without the later TLS accesses even
     * running. */
    {
        unsigned long tp = get_tp();
        unsigned long self = tp ? *(volatile unsigned long *)tp : 0;
        unsigned long block = self ? *(volatile unsigned long *)(self + 8) : 0;

        check("the installed thread pointer carries TCB and image",
              tp != 0 && tp % 16 == 0 && self > tp && block == tp &&
              tdata_seed == 0x6b1aL);
    }
    /* The sixth argument sits in x6 on the way in. Both of these maps
     * fail once `mov x5, x6` leaves syscall.S: x5 would keep a5 = -1,
     * which is not a page-aligned offset. */
    handle = __gs_syscall6(SYS_mmap, 0, 65536, 3, 0x22, -1, 0);
    check("mmap with offset 0 in x6 maps", handle >= 0);
    check("mmap with offset 4096 in x6 maps",
          __gs_syscall6(SYS_mmap, 0, 4096, 3, 0x22, -1, 4096) >= 0);
    check("mmap rejects an unaligned offset",
          __gs_syscall6(SYS_mmap, 0, 4096, 3, 0x22, -1, 1) == -22);

    /* The kernel's -errno arrives in x0, and only the C wrapper turns it
     * into -1 plus errno. */
    errno = 0;
    check("close(-1) returns -EBADF raw",
          __gs_syscall6(SYS_close, -1, 0, 0, 0, 0, 0) == -9);
    check("the raw call leaves errno alone", errno == 0);
    check("getpid is positive",
          __gs_syscall6(SYS_getpid, 0, 0, 0, 0, 0, 0) > 0);
    check("syscall(SYS_getpid) is positive", syscall(SYS_getpid) > 0);

    /* fd 2: the gate parses the contract lines on stdout, and a stray
     * "x" there would corrupt the line it belongs to. */
    check("write returns the length", write(2, "x", 1) == 1);
    check("write of zero bytes returns 0", write(1, "", 0) == 0);
    errno = 0;
    check("open of a missing path is ENOENT",
          open("/gs-entry-abi-no-such-file", O_RDONLY) == -1 && errno == 2);
    errno = 0;
    check("read on a bad fd is EBADF", read(0x7fff, &limit, 1) == -1
          && errno == 9);
    errno = 0;
    check("close on a bad fd is EBADF", close(0x7fff) == -1 && errno == 9);
    /* __gs_start_c has already called getrlimit for the main stack; the
     * probe asserts the value it had to get right. */
    check("getrlimit reports the stack",
          getrlimit(RLIMIT_STACK, &limit) == 0
          && (limit.rlim_cur == RLIM_INFINITY || limit.rlim_cur >= 4096));

    /* Not "ok ...": the parser of the gate reads the per-contract lines
     * and refuses a name it does not know. */
    emit(failures == 0 ? "abi: every contract ok\n" : "abi: FAILED\n");
    return failures == 0 ? 0 : 1;
}
'''

# The nine steps of the entry contract, named the same way in both
# architectures so the order can be compared. The pairs are (label, regex
# over the code, comments stripped). The order rules below hold for both
# files even though x86 fills auxv before stack_top and aarch64 the other
# way round.
X86_STEPS = [
    ("take argc from the stack", r"movq \(%rsp\), %rdi"),
    ("compute argv", r"leaq 8\(%rsp\), %rsi"),
    ("compute envp from argc", r"leaq 16\(%rsp,%rdi,8\), %rdx"),
    ("walk envp to its NULL", r"cmpq \$0, \(%rax\)"),
    ("keep the initial stack top", r"movq %rsp, %rcx"),
    ("find auxv past that NULL", r"leaq 8\(%rax\), %r8"),
    ("align SP down to 16", r"andq \$-16, %rsp"),
    ("call __gs_start_c", r"call __gs_start_c"),
    ("trap after the call", r"ud2"),
]

A64_STEPS = [
    ("take argc from the stack", r"ldr x0, \[sp\]"),
    ("compute argv", r"add x1, sp, #8"),
    ("compute envp from argc", r"add x2, x1, x0, lsl #3"),
    ("walk envp to its NULL", r"cbnz x10"),
    ("keep the initial stack top", r"mov x3, sp"),
    ("find auxv past that NULL", r"mov x4, x9"),
    ("align SP down to 16", r"and x9, x9, #-16"),
    ("call __gs_start_c", r"bl __gs_start_c"),
    ("trap after the call", r"brk #0"),
]

# (before, after) over the labels above: what both entries must do in
# what order, whatever the instruction spelling is.
ORDER_RULES = [
    ("take argc from the stack", "compute argv"),
    ("compute argv", "compute envp from argc"),
    ("compute envp from argc", "walk envp to its NULL"),
    ("walk envp to its NULL", "align SP down to 16"),
    ("keep the initial stack top", "align SP down to 16"),
    ("find auxv past that NULL", "align SP down to 16"),
    ("align SP down to 16", "call __gs_start_c"),
    ("call __gs_start_c", "trap after the call"),
]


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def run_tool(cmd, timeout=600, env=None):
    """subprocess.run that turns a missing program into a FAIL line: this
    gate reports a missing tool, it never tracebacks past one."""
    try:
        return subprocess.run(cmd, capture_output=True, text=True,
                              timeout=timeout, env=env)
    except FileNotFoundError:
        raise RuntimeError("%s is not installed" % cmd[0]) from None


def check_tools(spec):
    """Every tool the probe needs, with the reason it is needed. A
    missing one is a FAIL: the probe runs on the machine that built the
    target, and skipping would hide the whole acceptance."""
    cc = fixture_run.cc_for(TARGET)
    for tool, why in ((cc, "it compiles the probe for the target"),
                      (spec["qemu"], "it runs the probe"),
                      ("llvm-objdump", "it disassembles crt0.o"),
                      ("readelf", "it reads the ELF type"),
                      ("nm", "it reads the undefined symbols")):
        require(shutil.which(tool) is not None,
                "%s is not installed: %s (the probe fails, it does not "
                "skip)" % (tool, why))
    return cc


def write_sources(tmp):
    probe = os.path.join(tmp, "entry_probe.c")
    with open(probe, "w") as f:
        f.write(PROBE_C)
    return probe


def build_probe(cc, crt0, archive, probe, exe):
    """The link the harness does for a fixture: the target's compiler,
    its own include set, the profile's program flags, then this task's
    crt0.o and the stage archive. Only the probe's own object goes in:
    the archive must answer every library symbol, because that is what
    the thread-pointer contract below measures."""
    cflags, ldflags = fixture_run.flags_for(TARGET)
    for flag in ("-nostdlib", "-static", "-no-pie", "-Wl,-e,_start"):
        require(flag in ldflags,
                "the %s link flags lost %s: %r" % (TARGET, flag, ldflags))
    cmd = ([cc] + cflags + fixture_run.include_flags(cc) + ldflags +
           [probe, crt0, archive, "-o", exe])
    proc = run_tool(cmd)
    require(proc.returncode == 0 and os.path.isfile(exe),
            "the probe did not link:\n%s\n%s%s"
            % (" ".join(cmd), proc.stdout, proc.stderr))


def run_probe(exe, args):
    """Run the probe under the target's qemu with one environment
    variable. A fixed env is the point: the probe checks its own marker
    in envp, so what the gate's shell happens to export must not reach
    it. The emulator is resolved to an absolute path first, so the
    program runs with no PATH of its own, and qemu is still found."""
    prefix = fixture_run.qemu_prefix(TARGET)
    require(prefix, "target %s has no qemu in the table" % TARGET)
    emulator = shutil.which(prefix[0])
    require(emulator is not None,
            "%s is not installed (the probe fails, it does not skip)"
            % prefix[0])
    return run_tool([emulator, exe] + args, timeout=120,
                    env={"GS_PROBE_ENV": "42"})


def parse_checks(out):
    """name -> ok, from the probe's own lines."""
    done = {}
    for line in out.splitlines():
        match = re.match(r"^(ok|not-ok) (.+)$", line.strip())
        if match:
            done[match.group(2)] = match.group(1) == "ok"
    return done


def case_probe_run(exe):
    """(1) The entry contract and the syscall contract, under qemu."""
    proc = run_probe(exe, ["one", "two", "three"])
    got = parse_checks(proc.stdout)
    missing = [name for name in CHECKS if name not in got]
    extra = [name for name in got if name not in CHECKS]
    require(not missing, "the probe never reported %r (exit %d):\n%s%s"
            % (", ".join(missing), proc.returncode, proc.stdout,
               proc.stderr))
    require(not extra, "the probe reported contracts this test does not "
                       "know: %s" % ", ".join(sorted(extra)))
    for name in CHECKS:
        print("  %-4s %s" % ("ok" if got[name] else "FAIL", name))
    bad = [name for name in CHECKS if not got[name]]
    require(not bad, "the probe failed %d contract(s): %s (exit %d)"
            % (len(bad), ", ".join(bad), proc.returncode))
    require(proc.returncode == 0 and "abi: every contract ok" in proc.stdout,
            "every contract is ok but the probe did not say so: exit %d, "
            "stdout %r" % (proc.returncode, proc.stdout))
    print("PASS entry abi: crt0 unpacks argc, argv, envp and auxv under "
          "qemu, and __gs_syscall6 shifts x1..x6 into x0..x5")


def case_exit_code(exe):
    """(2) main's return value reaches exit_group through exit/_exit."""
    proc = run_probe(exe, ["code7"])
    require(proc.returncode == 7,
            "the probe exited %d, expected 7 from exit_group: %s%s"
            % (proc.returncode, proc.stdout, proc.stderr))
    print("PASS entry abi: exit carries main's code out of exit_group")


def case_elf(exe):
    """(3) A freestanding program of the target: run.py's elf_check, the
    same gate a fixture build passes - the numeric e_machine, the EXEC
    type, and no INTERP or NEEDED header. This file used to keep a local
    copy of the checks and had lost the two dynamic assertions, so the
    delegation is itself a fix. The undefined-symbol assert stays here:
    an empty list is what proves the probe linked against the archive
    instead of against definitions passed on the link line."""
    error = fixture_run.elf_check(exe, TARGET)
    require(error is None, "the probe is not a freestanding %s program: %s"
            % (TARGET, error))
    proc = run_tool(["nm", "-u", exe])
    require(proc.returncode == 0, "nm -u failed: " + proc.stderr)
    require(not proc.stdout.strip(),
            "the probe still has undefined symbols:\n" + proc.stdout)
    print("PASS entry abi: the probe passes run.py elf_check (e_machine, "
          "EXEC, no INTERP, no NEEDED) and has no undefined symbol")


def case_crt0_disassembly(crt0):
    """(4) What no run can show: SP is aligned through a register before
    the call, and stack_top is the SP that crt0 found, not the masked
    one. The kernel enters with an aligned SP already, so the probe
    cannot see the mask - the instruction stream can."""
    proc = run_tool(["llvm-objdump", "-dr", crt0])
    require(proc.returncode == 0, "llvm-objdump -dr failed: " + proc.stderr)
    text = re.sub(r"\s+", " ", proc.stdout)
    steps = [
        ("argc from the stack", r"ldr x0, \[sp\]"),
        ("argv as sp + 8", r"add x1, sp, #0x8"),
        ("envp from argc", r"add x2, x1, x0, lsl #3"),
        ("the envp walk", r"ldr x10, \[x9\], #0x8"),
        ("the walk loops until NULL", r"cbnz x10"),
        ("stack_top from the initial SP", r"mov x3, sp"),
        ("auxv from the walk's end", r"mov x4, x9"),
        ("SP goes through a register", r"mov x9, sp"),
        ("SP is masked to 16", r"and x9, x9, #(0xfffffffffffffff0|-16)"),
        ("the masked SP is installed", r"mov sp, x9"),
        ("the call", r"bl 0x[0-9a-f]+ <_start\+0x[0-9a-f]+>"),
        ("the call targets __gs_start_c", r"R_AARCH64_CALL26 __gs_start_c"),
        ("the trap after it", r"brk #0"),
    ]
    seen = {}
    for label, pattern in steps:
        match = re.search(pattern, text)
        require(match, "crt0.o has no %s (%s) in:\n%s"
                % (label, pattern, proc.stdout))
        seen[label] = match.start()
    order = [label for label, _ in steps]
    for before, after in zip(order, order[1:]):
        require(seen[before] < seen[after],
                "crt0.o does %s before %s:\n%s"
                % (after, before, proc.stdout))
    print("PASS entry abi: crt0.o masks SP to 16 through a register after "
          "saving the initial SP and before the call to __gs_start_c")


def strip_comments(text):
    """The code without /* */ blocks: a contract step has to be an
    instruction, not a word of the comment that explains it (the aarch64
    entry names x86's ud2 in a comment, for instance)."""
    return re.sub(r"/\*.*?\*/", " ", text, flags=re.S)


def case_source_parity():
    """(5) The same entry contract in both architectures, step by step.
    This is the check that a dropped instruction in crt0.S cannot hide
    behind a kernel that already hands out an aligned stack."""
    tables = (("arch/x86_64/crt0.S", X86_STEPS),
              ("arch/aarch64/crt0.S", A64_STEPS))
    for relative, steps in tables:
        path = os.path.join(ROOT, "src", "libgs_c", relative)
        require(os.path.isfile(path), "missing " + path)
        with open(path, encoding="utf-8") as f:
            code = strip_comments(f.read())
        found = {}
        for label, pattern in steps:
            match = re.search(pattern, code)
            require(match, "%s does not %s (%s)"
                    % (relative, label, pattern))
            found[label] = match.start()
        for before, after in ORDER_RULES:
            require(found[before] < found[after],
                    "%s does %s before %s" % (relative, after, before))
        # And the trap belongs to the architecture: ud2 is x86, brk is
        # aarch64, and either file assembling does not prove it traps the
        # way its own entry should.
        require(("ud2" in code) != ("brk #0" in code),
                "%s has both or neither trap form" % relative)
    print("PASS entry abi: arch/aarch64/crt0.S carries the same entry "
          "steps, in the same order, as arch/x86_64/crt0.S")


def main():
    argv = sys.argv[1:]
    lib_dir = None
    if "--lib-dir" in argv:
        at = argv.index("--lib-dir")
        if at + 1 >= len(argv):
            return fail("--lib-dir needs a directory")
        lib_dir = argv[at + 1]
    spec = targets.TARGETS.get(TARGET)
    if spec is None:
        return fail("no %s entry in the generated target table" % TARGET)
    try:
        cc = check_tools(spec)
        root = lib_dir if lib_dir else targets.libc_dir(TARGET)
        crt0 = os.path.join(root, spec["crt0"])
        archive = os.path.join(root, "libgs_c.a")
        for artifact in (crt0, archive):
            require(os.path.isfile(artifact),
                    "missing " + artifact + "; build the library first "
                    "(cmake -B build), or pass --lib-dir")
        with tempfile.TemporaryDirectory(prefix="gs-entry-abi-") as tmp:
            probe = write_sources(tmp)
            exe = os.path.join(tmp, "entry_probe")
            build_probe(cc, crt0, archive, probe, exe)
            case_probe_run(exe)
            case_exit_code(exe)
            case_elf(exe)
            case_crt0_disassembly(crt0)
            case_source_parity()
        print("PASS entry abi: the aarch64 entry point and the syscall ABI "
              "hold under qemu")
        return 0
    except (RuntimeError, FileNotFoundError) as exc:
        return fail(str(exc))


if __name__ == "__main__":
    sys.exit(main())
