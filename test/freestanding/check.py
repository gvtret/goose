#!/usr/bin/env python3
"""Hermetic acceptance for the freestanding libgs_c profile.

Builds the goose applications with --freestanding --target, checks each
artifact is a static non-PIE executable with the target's numeric
e_machine and no system libraries, compares its defined symbols against
libgs_c.sym, runs it in a chroot with only the program (under the
target's static qemu when the host cannot run it), and checks the
stack-reserve behavior. It also drives abi_test.py and run.py's
--profile, --compile-runtime and --math-accuracy modes (the latter
against mathcheck.py and the recorded ULP baseline), so one command
covers the whole freestanding profile; --docs --package stays a
separate pre-merge check. The program gates accept only --exe
build/goose: run.py drives them with build/goose, and the math gate
also depends on the target's libgs_c.a and crt0.o
(test/freestanding/targets.py: libc_dir). The bare targets
(aarch64-none, riscv32-none, esp32-none; their crt0 field is a
linker-script flag) get their own section: no goose program is
compiled, no chroot and no hosted math, but the prebuilt archive is
assembled, the built fixture's ELF is machine-checked and, when the
target's spec names a static system emulator, the fixture is executed
under it (check.py: bare_check, check_bare_run). A tool the gates run
by name - readelf, strace, ar, the target's qemu, the disassembler -
has to be installed: check.py fails up front otherwise, it never skips
past a missing one. That list also holds two compilers: the target's
own (its table default_cc, or $CC for the default target) and the
aarch64 cross gcc the ABI probe compiles with - the probe runs on every
target, so an x86-only machine hits this early requirement by design,
not by accident.
"""

import argparse
import os
import pty
import re
import shutil
import subprocess
import sys
import tempfile

import run as fixture_run
import targets

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.join(ROOT, "build")
RUN = os.path.join(HERE, "run.py")

# The bare fixture per target name, not per arch: aarch64-none and
# riscv32-none write different outputs, and esp32-none shares t_bare32
# but selects its own GPIO2/UART0 path through GS_BARE_ESP32. A missing
# key is a hard failure, not a fallback to another target's fixture.
BARE_FIXTURES = {
    "aarch64-none": "t_bare",
    "riscv32-none": "t_bare32",
    "esp32-none": "t_bare32",
}

FIXTURES = [
    "t_hello", "t_tls", "t_mem", "t_file", "t_stdio", "t_printf",
    "t_dir", "t_time", "t_signal", "t_thread", "t_sync", "t_stackattr",
    "t_math", "t_setjmp",
]
# The application list and their expected stdout live in run.py's
# GOOSE_EXPECTED; deriving them here keeps the two harnesses from
# drifting apart. Every t_app_*.goose must have an entry there; main()
# fails via require if one is missing, so a new application without an
# expected line fails loudly instead of silently skipping the ELF,
# manifest, chroot and strace checks below.
APPS = sorted(fixture_run.GOOSE_EXPECTED)
APP_OUTPUT = fixture_run.GOOSE_EXPECTED
# Fixtures proving libc semantics, run in chroot like the apps.
SELFTEST = ["posix_selftest", "t_forexit"]
SELFTEST_OUTPUT = {
    "t_forexit": "",
}

# posix_selftest: the exact ok-line each covered symbol must print,
# group -> lines. The chroot run compares its ok-lines as a set against
# POSIX_SYMBOLS_CHROOT; the mandatory non-chroot run compares against
# the full POSIX_SYMBOLS.
POSIX_SYMBOLS = {
    "memory": [
        "ok memory: malloc",
        "ok memory: calloc",
        "ok memory: realloc",
        "ok memory: free",
        "ok memory: memcpy",
        "ok memory: memmove",
        "ok memory: memset",
        "ok memory: memcmp",
        "ok memory: memchr",
    ],
    "strings": [
        "ok strings: strlen",
        "ok strings: strcmp",
        "ok strings: strncmp",
        "ok strings: strcpy",
        "ok strings: strncpy",
        "ok strings: strcat",
        "ok strings: strchr",
        "ok strings: strrchr",
        "ok strings: strstr",
        "ok strings: strdup",
        "ok strings: strerror",
    ],
    "stdio": [
        "ok stdio: fopen",
        "ok stdio: fdopen",
        "ok stdio: fclose",
        "ok stdio: fread",
        "ok stdio: fwrite",
        "ok stdio: fflush",
        "ok stdio: ferror",
        "ok stdio: fputc",
        "ok stdio: fputs",
        "ok stdio: fprintf",
        "ok stdio: printf",
        "ok stdio: snprintf",
        "ok stdio: vsnprintf",
        "ok stdio: setvbuf",
        "ok stdio: flockfile",
        "ok stdio: funlockfile",
        "ok stdio: getc_unlocked",
    ],
    "files": [
        "ok files: open",
        "ok files: openat",
        "ok files: close",
        "ok files: read",
        "ok files: write",
        "ok files: lseek",
        "ok files: fstat",
        "ok files: stat",
        "ok files: lstat",
        "ok files: mkdir",
        "ok files: unlink",
        "ok files: rename",
        "ok files: rmdir",
        "ok files: fsync",
        "ok files: fchmod",
        "ok files: fcntl",
        "ok files: readlink",
    ],
    "dirs": [
        "ok dirs: opendir",
        "ok dirs: readdir",
        "ok dirs: closedir",
    ],
    "qsort": [
        "ok qsort: qsort",
    ],
    "time": [
        "ok time: time",
        "ok time: clock_gettime",
        "ok time: nanosleep",
    ],
    "process": [
        "ok process: getpid",
        "ok process: getppid",
        "ok process: getenv",
        "ok process: environ",
        "ok process: sysconf",
        "ok process: sched_yield",
        "ok process: getentropy",
        "ok process: getrlimit",
        "ok process: rand",
        "ok process: srand",
        "ok process: fork wait",
        "ok process: fork exit code",
        "ok process: exec self",
        "ok process: execvp enoent",
        "ok process: pipe",
        "ok process: dup2",
        "ok process: dup2 same fd",
        "ok process: system",
        "ok process: popen",
    ],
    "syscalls": [
        "ok syscalls: syscall",
        "ok syscalls: pause",
    ],
    "signals": [
        "ok signals: sigaction",
        "ok signals: sigaltstack",
        "ok signals: raise",
        "ok signals: kill",
        "ok signals: sigemptyset",
        "ok signals: sigaddset",
        "ok signals: sigprocmask",
    ],
    "threads": [
        "ok threads: create",
        "ok threads: join",
        "ok threads: self",
        "ok threads: exit",
        "ok threads: equal",
        "ok threads: detach",
        "ok threads: once",
        "ok threads: key_create",
        "ok threads: key_delete",
        "ok threads: getspecific",
        "ok threads: setspecific",
        "ok threads: mutex_init",
        "ok threads: mutex_lock",
        "ok threads: mutex_trylock",
        "ok threads: mutex_unlock",
        "ok threads: mutex_destroy",
        "ok threads: cond_init",
        "ok threads: cond_wait",
        "ok threads: cond_signal",
        "ok threads: cond_timedwait",
        "ok threads: cond_broadcast",
        "ok threads: cond_destroy",
        "ok threads: condattr_init",
        "ok threads: condattr_destroy",
        "ok threads: condattr_setclock",
        "ok threads: attr_init",
        "ok threads: attr_destroy",
        "ok threads: attr_setdetachstate",
        "ok threads: attr_getdetachstate",
        "ok threads: attr_setstacksize",
        "ok threads: attr_getstacksize",
        "ok threads: attr_getattr_np",
        "ok threads: attr_getstack",
        "ok threads: deferred",
    ],
    "net": [
        "ok net: socketpair",
        "ok net: udp sendto recvfrom",
        "ok net: tcp loopback",
        "ok net: setsockopt getsockopt",
        "ok net: poll",
        "ok net: select",
        "ok net: inet_pton_ntop",
        "ok net: ppoll eintr",
        "ok net: ppoll sigmask",
        "ok net: getaddrinfo numeric",
        "ok net: getaddrinfo hosts",
        "ok net: getnameinfo numeric",
        "ok net: getaddrinfo null v4",
        "ok net: getaddrinfo null v6",
        "ok net: unsetenv path",
        "ok net: getnameinfo short salen",
        "ok net: dns optional",
    ],
    "termios": [
        "ok termios: isatty",
        "ok termios: tcgetattr enotty",
        "ok termios: cfmakeraw",
        "ok termios: tcgets real",
    ],
    "sync2": [
        "ok sync2: sem init post wait",
        "ok sync2: sem trywait",
        "ok sync2: sem timedwait timeout",
        "ok sync2: sem open close unlink",
        "ok sync2: sem cross process",
        "ok sync2: rwlock",
        "ok sync2: barrier",
        "ok sync2: atexit",
    ],
    "format": [
        "ok format: %n",
        "ok format: %hn",
        "ok format: %hhn",
        "ok format: %ln",
        "ok format: %n snprintf truncation",
    ],
}

# The ok-lines the windows target never prints: POSIX_SYMBOLS minus
# this set is the whole windows expected set (one formula, POSIX_SYMBOLS
# below - the fixture guards and the owning tasks keep them in sync).
# Pinned in S8 Task 2 from the plan review appendix and design S8 4.20:
# all signals (7) and the signal-based pause; the fork/exec/wait group
# and system/popen (no CreateProcessW in S8); getentropy (every entropy
# source is outside kernel32+ws2_32); getppid, getrlimit, syscall;
# openat/readlink/lstat (no symlink or dirfd semantics); all termios
# (4, no tty ioctls); the named-semaphore cross-process line; net
# select/socketpair/ppoll eintr/ppoll sigmask (WSAPoll covers the poll
# line only), the hosts-file mechanism and the optional DNS line; the
# thread lines that need the Linux TCB mechanics (attr_getattr_np,
# attr_getstack, deferred - Task 6 may still implement attr_getstack
# over the windows gs_tcb and un-exclude it, documented).
POSIX_SYMBOLS_WINDOWS_EXCLUDED = set([
    "ok signals: sigaction",
    "ok signals: sigaltstack",
    "ok signals: raise",
    "ok signals: kill",
    "ok signals: sigemptyset",
    "ok signals: sigaddset",
    "ok signals: sigprocmask",
    "ok files: openat",
    "ok files: readlink",
    "ok files: lstat",
    "ok process: getentropy",
    "ok process: getppid",
    "ok process: getrlimit",
    "ok process: fork wait",
    "ok process: fork exit code",
    "ok process: exec self",
    "ok process: execvp enoent",
    "ok process: system",
    "ok process: popen",
    "ok syscalls: syscall",
    "ok syscalls: pause",
    "ok termios: isatty",
    "ok termios: tcgetattr enotty",
    "ok termios: cfmakeraw",
    "ok termios: tcgets real",
    "ok sync2: sem cross process",
    # The windows atexit form (argv[0] re-run mechanics) is deferred to
    # Task 8 per design 3.3; until it lands the selftest prints this
    # line only on POSIX.
    "ok sync2: atexit",
    "ok net: select",
    "ok net: socketpair",
    "ok net: ppoll eintr",
    "ok net: ppoll sigmask",
    "ok net: dns optional",
    "ok net: getaddrinfo hosts",
    "ok threads: attr_getattr_np",
    "ok threads: attr_getstack",
    "ok threads: deferred",
])

# The windows expected set, the one formula: the full set minus the
# excluded lines. Materialized once at import like POSIX_SYMBOLS_CHROOT.
POSIX_SYMBOLS_WINDOWS = {
    group: [line for line in lines
            if line not in POSIX_SYMBOLS_WINDOWS_EXCLUDED]
    for group, lines in POSIX_SYMBOLS.items()
}

# The closure of the exclusion itself: every excluded line must exist
# in POSIX_SYMBOLS. An excluded line nothing defines would silently
# narrow the windows gate - the formula above would wait for one line
# fewer than the fixture prints once the line lands (S8 task 2 review
# M1). Checked at import (require is not up yet), so the narrowing
# cannot survive a gate run.
_posix_symbols_flat = set(
    line for lines in POSIX_SYMBOLS.values() for line in lines)
_posix_excluded_unknown = POSIX_SYMBOLS_WINDOWS_EXCLUDED - _posix_symbols_flat
if _posix_excluded_unknown:
    raise RuntimeError(
        "POSIX_SYMBOLS_WINDOWS_EXCLUDED holds lines POSIX_SYMBOLS does "
        "not define: %s - an exclusion without a definition silently "
        "narrows the windows gate" % ", ".join(sorted(_posix_excluded_unknown)))

POSIX_SELFTEST_FINAL = "ok posix selftest"

# The ok-lines only a non-chroot run can print: system/popen need
# /bin/sh, named semaphores need /dev/shm, the optional DNS lines need
# the host's resolver - the empty chroot root has none of these. The
# owning task adds each of its full-only lines to POSIX_SYMBOLS and to
# this set in the same commit; every other new line goes to
# POSIX_SYMBOLS alone and lands in both runs.
POSIX_SYMBOLS_FULL_ONLY = set(
    ["ok net: dns optional",
     "ok process: system",
     "ok process: popen",
     "ok termios: tcgets real",
     "ok sync2: sem open close unlink",
     "ok sync2: sem cross process"],
)

# The chroot subset: the full set minus the full-only lines. This is a
# materialized snapshot built once at import, not a lazy view of
# POSIX_SYMBOLS: appending to POSIX_SYMBOLS in place below this point
# would not reach it. The protection is that both literals above are
# edited together, in the same commit as this comprehension - a task
# touching only POSIX_SYMBOLS after this line gets a stale chroot
# expectation and fails its gate loudly.
POSIX_SYMBOLS_CHROOT = {
    group: [line for line in lines if line not in POSIX_SYMBOLS_FULL_ONLY]
    for group, lines in POSIX_SYMBOLS.items()
}


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def run(cmd, cwd=None, env=None, timeout=600, stdin=None):
    """fixture_run.run_cmd: a timeout raises RuntimeError, not
    TimeoutExpired, so the gates print FAIL instead of a traceback."""
    return fixture_run.run_cmd(cmd, timeout=timeout, cwd=cwd, env=env,
                               stdin=stdin, capture_output=True, text=True)


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def dis_for(spec):
    """The disassembler that reads this target's objects and images. GNU
    objdump reads x86-64 natively; the Xtensa binutils must be the cross
    objdump, because llvm-objdump (LLVM 20.1.8 on the development host)
    decodes Xtensa only partially: short and extended opcodes come out as
    <unknown> and branch targets lose their symbol names, so the gate's
    mnemonics and its <main> anchor cannot be read from that output.
    Everything else (aarch64, riscv32) is read by llvm-objdump, which the
    host's GNU objdump cannot decode everywhere. An os=windows target is
    PE/COFF: only the mingw objdump reads its images and archives."""
    if spec.get("os") == "windows":
        return "x86_64-w64-mingw32-objdump"
    arch = spec["arch"]
    if arch == "x86_64":
        return "objdump"
    if arch == "xtensa":
        return "xtensa-esp32-elf-objdump"
    return "llvm-objdump"


def nm_for(spec):
    """The nm that reads this target's images: the host nm reads ELF,
    the mingw nm reads PE/COFF."""
    if spec.get("os") == "windows":
        return "x86_64-w64-mingw32-nm"
    return "nm"


def required_tools(spec):
    """The tools the gates below run by name for this target. check.py
    checks them before anything else: a missing required tool is a
    FAIL, never a silent skip. The compilers belong here too - the
    target's own (what run.py will exec: $CC for the default target,
    its default_cc otherwise) and the aarch64-linux cross compiler the
    ABI probe compiles with inside every gate run. The disassembler
    depends on the architecture: GNU objdump cannot read aarch64 on
    some hosts, llvm-objdump can. An os=windows target needs no
    readelf/ldd/strace (none of them read PE): its image checks run on
    the mingw binutils and its runs on wine."""
    tools = [fixture_run.cc_for(spec["name"]),
             targets.TARGETS["aarch64-linux"]["default_cc"]]
    if spec["os"] == "windows":
        tools += ["file", "wine", "wineserver", dis_for(spec), nm_for(spec)]
        return list(dict.fromkeys(tools))
    tools += ["file", "readelf", "nm", "ldd", "strace", "ar"]
    tools.append(dis_for(spec))
    if spec["qemu"]:
        tools.append(spec["qemu"])
    return list(dict.fromkeys(tools))  # keep order, drop the duplicate cc


def bare_tools(spec):
    """The tools the bare section runs. No goose, no chroot and no
    ldd/strace: there is no hosted program to run or trace, only the
    archive to assemble and the ELF to inspect. A bare target whose
    spec names a system emulator (qemu-system-*) does need that
    emulator: check.py runs the fixture under it to prove the UART
    handshake and exit path. A missing tool is still a FAIL."""
    tools = [fixture_run.cc_for(spec["name"]), "file", "readelf", "nm", "ar"]
    tools.append(dis_for(spec))
    if spec.get("qemu", "").startswith("qemu-system"):
        tools.append(spec["qemu"])
    return list(dict.fromkeys(tools))


def _is_static(path):
    proc = run(["file", "-L", path])
    return "static" in proc.stdout


def chroot_qemu(spec):
    """The qemu the chroot run copies into the empty root: a dynamic
    emulator cannot load its own interpreter there, so only a static
    one qualifies - the target's qemu if it is static, else the distro's
    -static sibling. None when the target runs natively; a target that
    needs qemu with no static option anywhere fails the gate."""
    name = spec["qemu"]
    if not name:
        return None
    for candidate in (name, name + "-static"):
        path = shutil.which(candidate)
        if path and _is_static(path):
            return path
    raise RuntimeError("no static " + name + " for the chroot run: "
                       "the target's qemu and its -static sibling are "
                       "both dynamic or absent (fail, not skip)")


def build_app(goose, tmp, stem, spec, extra=()):
    env = dict(os.environ)
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    exe = os.path.join(tmp, stem)
    src = os.path.join(HERE, stem + ".goose")
    proc = run([goose, "build", "--freestanding", "--target", spec["name"],
                "-o", exe] + list(extra) + [src], cwd=tmp, env=env)
    require(proc.returncode == 0, "goose build %s failed:\n%s%s"
            % (stem, proc.stdout, proc.stderr))
    return exe


def readelf(path, option):
    proc = run(["readelf", option, "--wide", path])
    require(proc.returncode == 0, "readelf %s failed: %s"
            % (option, proc.stderr.strip()))
    return proc.stdout


def check_elf(path, spec):
    require(fixture_run.elf_machine_ok(path, spec["name"]),
            "ELF e_machine is not %s, the machine of target %s"
            % (spec["elf_machine"], spec["name"]))
    proc = run(["file", path])
    require("statically linked" in proc.stdout,
            "not statically linked: " + proc.stdout.strip())
    require("INTERP" not in readelf(path, "-l"),
            "ELF has an INTERP program header")
    require("NEEDED" not in readelf(path, "-d"),
            "ELF has a NEEDED entry")
    require("EXEC" in readelf(path, "-h"), "ELF is not a non-PIE executable")
    sections = readelf(path, "-SW")
    for section in (".plt", ".rela.plt"):
        require(section not in sections, "ELF has " + section)

    proc = run(["ldd", path])
    text = proc.stdout + proc.stderr
    require("not a dynamic executable" in text,
            "ldd did not report a static executable: " + text.strip())

    proc = run(["nm", "-D", path])
    text = proc.stdout + proc.stderr
    require(proc.returncode == 0 and ("no symbols" in text or not text.strip()),
            "nm -D found dynamic symbols: " + text.strip())

    proc = run(["nm", "-u", path])
    require(proc.returncode == 0 and not proc.stdout.strip(),
            "undefined symbols remain:\n" + proc.stdout)

    # The dynamic-symbol table must not name glibc, and the entry must not
    # call into a libc start helper (a hidden static libc would still show
    # up as a call from _start's caller chain). Disassembly-based checks
    # use the tool that reads this target: GNU objdump is fine for x86-64
    # and blind to aarch64 on some hosts, llvm-objdump handles both.
    # Static binaries are "not a dynamic object" for the disassembler
    # (nonzero exit, empty table), so only the table contents are
    # asserted, not the -T exit code.
    dis = "objdump" if spec["arch"] == "x86_64" else "llvm-objdump"
    proc = run([dis, "-T", path])
    require("GLIBC_" not in proc.stdout,
            "%s -T names a glibc symbol:\n" % dis + proc.stdout)
    proc = run([dis, "-d", path])
    require(proc.returncode == 0 and "__libc_start_main" not in proc.stdout,
            "disassembly references __libc_start_main")


def check_pe(path, spec):
    """The image acceptance of an os=windows program, replacing
    check_elf: `file` says PE32+ console; the import table names only
    the target's import_dlls (direct DLL linking, design S8 4.15 - the
    mingw CRT and msvcrt must never appear); the subsystem is 3
    (console); no undefined symbols remain (nm -u of a PE names the
    imports it resolved from the DLLs, so only a leftover reference
    fails here)."""
    proc = run(["file", path])
    require("PE32+" in proc.stdout and "console" in proc.stdout,
            "not a PE32+ console executable: " + proc.stdout.strip())
    dis = dis_for(spec)
    proc = run([dis, "-x", path])
    require(proc.returncode == 0, "%s -x failed: %s"
            % (dis, proc.stderr.strip()))
    allowed = {dll.lower() for dll in spec["import_dlls"]}
    imported = re.findall(r"DLL Name: (\S+)", proc.stdout)
    require(imported, "the import table is empty: nothing resolved")
    for dll in imported:
        require(dll.lower() in allowed,
                "the import table names %s, outside %r"
                % (dll, sorted(allowed)))
    subsystem = re.search(r"Subsystem\s+([0-9a-fA-F]+)", proc.stdout)
    require(subsystem is not None,
            "objdump -x shows no Subsystem line")
    require(int(subsystem.group(1), 16) == 3,
            "the PE subsystem is %s, not 3 (console)" % subsystem.group(1))
    proc = run([nm_for(spec), "-u", path])
    # mingw ld always emits an undefined _pei386_runtime_relocator
    # beside its ___RUNTIME_PSEUDO_RELOC_LIST__ machinery, even with
    # --disable-runtime-pseudo-reloc and no CRT to define it; our code
    # never calls it (the disassembly check right below proves that),
    # so it is the one allowed undefined symbol.
    # The symbol-aware filter (task-3-review.md M4, TODO closed here):
    # a name is a real unresolved reference only when no archive member
    # defines it. -ffunction-sections + --gc-sections leave stale U
    # entries for symbols the final image does define (weak resolves,
    # linker markers), and a substring list cannot tell them apart
    # without silently allowing anything that contains "abort". The
    # weak-underscore names (___crt_x*_start/end, __bss_*, __end__) and
    # the image's section symbols (U .text) are linker markers with no
    # definition anywhere: they resolve inside the link.
    archive_defined = set()
    proc_def = run([nm_for(spec), "--defined-only",
                    targets.libc_dir(spec["name"]) + "/libgs_c.a"])
    for line in proc_def.stdout.splitlines():
        fields = line.split()
        if len(fields) == 3:
            archive_defined.add(fields[2])
    markers = {"_pei386_runtime_relocator"}
    # `nm -u` on a PE prints no address: the symbol is the LAST field of
    # a two-field line ("U .text", "U _Exit"), unlike the ELF three-field
    # records the archive pass above reads. Two fields is the minimum,
    # so every undefined record is checked (fix round 1: the old
    # len(fields) < 3 skip threw away all of them and gated nothing).
    # The archive pass reads --defined-only WITHOUT -g: mingw keeps the
    # cross-section references of -ffunction-sections objects visible as
    # U records in the final image, including references to a static
    # function (U gs_env_name_eq), so the must-define set has to carry
    # local symbols too.
    for line in proc.stdout.splitlines():
        fields = line.split()
        if len(fields) < 2:
            continue
        name = fields[-1]
        if name in markers or name in archive_defined:
            continue
        # Section symbols and the image bounds markers resolve inside
        # the link.
        if name.startswith("__bss_") or name in (".text", "__end__"):
            continue
        # The weak-underscore CRT markers mingw ld emits beside its
        # runtime machinery, enumerated one by one: a blanket "___"
        # prefix rule would pass any missing ___* symbol (fix round 1).
        if name.startswith(("___crt_", "___tls_", "___RUNTIME_",
                            "___chkstk_ms")):
            continue
        require(False, "undefined symbols remain:\n" + proc.stdout)
    proc = run([dis, "-d", path])
    require(proc.returncode == 0, "%s -d failed: %s"
            % (dis, proc.stderr.strip()))
    require("_pei386_runtime_relocator" not in proc.stdout,
            "the disassembly calls _pei386_runtime_relocator: a "
            "runtime pseudo-reloc the image cannot resolve")


def check_windows_archive(lib_dir, spec):
    """The archive defines __emutls_get_address itself: mingw gcc
    compiles every __thread variable into emutls calls and -nostdlib
    leaves no libgcc (spike Task 1, section 4), so a link with any
    __thread variable fails unless our provider is in the archive."""
    proc = run([nm_for(spec), "-g", "--defined-only",
                os.path.join(lib_dir, "libgs_c.a")])
    require(proc.returncode == 0, "nm --defined-only failed: "
            + proc.stderr.strip())
    require("__emutls_get_address" in proc.stdout,
            "libgs_c.a does not provide __emutls_get_address: every "
            "__thread variable would fail to link")
    print("PASS %s: the archive provides __emutls_get_address"
          % spec["name"])


def windows_check(spec):
    """The windows acceptance at the layer's current stage: the
    artifacts are in place, the archive carries the emutls provider,
    and the fixture set builds as PE32+ console images with only the
    allowed imports and runs under wine. Fix round 1 (review m11)
    grows the stage to the five fixtures the S8 tasks have proven on
    Wine and real Windows; the owning tasks grow it further, and the
    final regression runs it whole (Task 8)."""
    lib_dir = targets.libc_dir(spec["name"])
    for name in ("libgs_c.a", "crt0.o", "libgs_c.sym"):
        require(os.path.isfile(os.path.join(lib_dir, name)),
                "missing " + os.path.join(lib_dir, name)
                + "; configure with x86_64-windows in GS_EXTRA_TARGETS "
                "and build the library first")
    check_windows_archive(lib_dir, spec)
    with tempfile.TemporaryDirectory(prefix="gs-win-") as tmp:
        for name in ("t_hello", "t_stdio", "t_file", "t_dir", "t_setjmp",
                     "t_time", "t_thread", "t_sync", "t_tls"):
            exe = os.path.join(tmp, name + ".exe")
            proc = run([sys.executable, RUN, "--fixture", name,
                        "--target", spec["name"], "--exe", exe,
                        "--check-elf"], timeout=300)
            require(proc.returncode == 0,
                    "%s failed:\n%s%s" % (name, proc.stdout, proc.stderr))
            print(proc.stdout, end="")
            check_pe(exe, spec)
    print("PASS freestanding acceptance")
    return 0


def check_bare_archive(lib_dir, spec):
    """The bare archive holds exactly the target's lib_sources under the
    flat unique member names (`ar` keeps base names only), and every
    member is an AArch64 object by its numeric e_machine, not by the
    directory name or readelf's wording. The crt0.o beside it is the
    same machine."""
    archive = os.path.join(lib_dir, "libgs_c.a")
    proc = run(["ar", "t", archive])
    require(proc.returncode == 0, "ar t failed: " + proc.stderr.strip())
    members = proc.stdout.split()
    expected = [src.replace("/", "_") + ".o" for src in spec["lib_sources"]]
    require(members == expected,
            "the bare archive members %r, expected the target's lib_sources "
            "under flat unique names %r" % (members, expected))
    with tempfile.TemporaryDirectory(prefix="gs-bare-") as tmp:
        proc = run(["ar", "x", archive], cwd=tmp)
        require(proc.returncode == 0, "ar x failed: " + proc.stderr.strip())
        for member in members:
            path = os.path.join(tmp, member)
            require(os.path.isfile(path), "ar x left out " + member)
            require(fixture_run.elf_machine_ok(path, spec["name"]),
                    "%s is not an %s object (numeric e_machine != %s)"
                    % (member, spec["machine"], spec["elf_machine"]))
    crt0 = os.path.join(lib_dir, "crt0.o")
    require(fixture_run.elf_machine_ok(crt0, spec["name"]),
            "crt0.o is not an %s object (numeric e_machine != %s)"
            % (spec["machine"], spec["elf_machine"]))
    print("PASS %s: archive holds the target's %d lib_sources as flat "
          "members, every member and crt0.o have e_machine %s"
          % (spec["name"], len(members), spec["elf_machine"]))


def check_bare_manifest(lib_dir, spec):
    """The manifest beside the bare archive must be the archive's defined
    global symbols, not a stale or unrelated file. The program gates
    check their manifest the same way; a bare artifact has no program
    gate to inherit it from."""
    archive = os.path.join(lib_dir, "libgs_c.a")
    proc = run(["nm", "-g", "--defined-only", archive])
    require(proc.returncode == 0, "nm --defined-only failed: "
            + proc.stderr.strip())
    names = set()
    for line in proc.stdout.splitlines():
        fields = line.split()
        if len(fields) >= 3:
            names.add(fields[2])
    path = os.path.join(lib_dir, "libgs_c.sym")
    with open(path) as stream:
        manifest = {line.strip() for line in stream if line.strip()}
    require(names == manifest,
            "libgs_c.sym does not match the archive's defined symbols: "
            "only in the manifest %r, only in the archive %r"
            % (sorted(manifest - names), sorted(names - manifest)))
    print("PASS %s: libgs_c.sym matches the archive's %d defined symbols"
          % (spec["name"], len(manifest)))


def section_span(exe):
    """{name: (addr, size)} of the sections readelf -SW prints, in bytes.
    readelf prints the section numbers in hex without a 0x prefix; the
    parse is strict enough to skip the header lines and the key below."""
    spans = {}
    pattern = re.compile(r"^\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9A-Fa-f]+)\s+"
                         r"[0-9A-Fa-f]+\s+([0-9A-Fa-f]+)\s+")
    for line in readelf(exe, "-SW").splitlines():
        match = pattern.match(line)
        if match:
            spans[match.group(1)] = (int(match.group(2), 16),
                                     int(match.group(3), 16))
    return spans


def check_bare_program(exe, spec):
    """The static checks of the built bare fixture: the ELF itself has
    to prove the skeleton. Every check below is a real property of the
    artifact, read from its bytes or its own disassembly. The function
    is architecture-aware: AArch64 and RISC-V have different mnemonics
    for the same contracts (call, copy loop, zero loop, syscall trap)."""
    # file -L follows symlinks; the binary must be static. The numeric
    # e_machine was already checked by run.py's elf_check.
    proc = run(["file", "-L", exe])
    require(proc.returncode == 0, "file -L failed: " + proc.stderr.strip())
    require("static" in proc.stdout,
            "not statically linked: " + proc.stdout.strip())

    header = readelf(exe, "-h")
    require(spec["machine"] in header and "Machine:" in header,
            "readelf -h does not name the %s machine:\n"
            % spec["machine"] + header)
    match = re.search(r"Entry point address:\s*(0x[0-9a-fA-F]+)", header)
    require(match is not None,
            "readelf -h has no entry point address:\n" + header)
    entry = int(match.group(1), 16)
    proc = run(["nm", exe])
    require(proc.returncode == 0, "nm failed: " + proc.stderr.strip())
    syms = {}
    for line in proc.stdout.splitlines():
        fields = line.split()
        if len(fields) >= 3:
            try:
                syms[fields[2]] = int(fields[0], 16)
            except ValueError:
                # `nm` also prints local mapping symbols such as `$d`; they
                # are not addresses and are irrelevant here.
                continue
    for symbol in ("_start", "__data_start", "__data_end",
                   "__data_load_start", "__bss_start", "_end"):
        require(symbol in syms, "nm has no " + symbol + " in the binary")
    start = syms["_start"]
    require(entry == start,
            "Entry point 0x%x is not _start at 0x%x" % (entry, start))

    # The section names must be exact: a substring test would accept
    # `.bssnothing` for `.bss` and say nothing about `.data`. Xtensa also
    # keeps its read-only strings and byte tables in .rodata so a byte
    # load goes through the data bus (see link.ld).
    sections = readelf(exe, "-S")
    section_names = set(re.findall(r"^\s*\[\s*\d+\]\s+(\S+)", sections,
                                   re.MULTILINE))
    required = (".data", ".bss", ".rodata") if spec["arch"] == "xtensa" \
        else (".data", ".bss")
    for section in required:
        require(section in section_names,
                "readelf -S has no %s section:\n" % section + sections)

    # Two LOAD segments, exactly one RX and one RW: the absence of RWX
    # alone would accept data mapped RX (executable and read-only) or R.
    programs = readelf(exe, "-l")
    require("RWX" not in programs and "RWE" not in programs,
            "a program header carries RWX/RWE permissions:\n" + programs)
    loads = [line.split() for line in programs.splitlines()
             if line.split()[:1] == ["LOAD"]]
    rx = [fields for fields in loads if " ".join(fields[6:-1]) == "R E"]
    rw = [fields for fields in loads if " ".join(fields[6:-1]) == "RW"]

    data_start = syms["__data_start"]
    data_end = syms["__data_end"]
    load_start = syms["__data_load_start"]
    require(data_start < data_end, "__data_start >= __data_end")

    if spec["arch"] == "xtensa":
        # ESP32/Xtensa: the image is three windows - IROM (code) at
        # 0x400D0020, DROM (rodata) at 0x3F400020 and DRAM (.data/.bss)
        # at 0x3FFB0000. esptool's elf2image copies every LOAD to its
        # own address, so PhysAddr == VirtAddr on the RW LOAD is the
        # contract here and the split-LMA assertion below does not
        # apply. An empty .rodata leaves a zero-size R PHDR at address 0
        # that elf2image drops, so exactly three LOADs cannot be
        # demanded for every fixture: the R window is required, and
        # pinned to 0x3F400020, only when .rodata has bytes.
        ronly = [fields for fields in loads
                 if " ".join(fields[6:-1]) == "R"]
        require(entry == 0x400d0020 and start == 0x400d0020,
                "the ESP32 entry is 0x%x and _start is 0x%x, expected both "
                "at 0x400d0020 (the first byte of the IROM segment)"
                % (entry, start))
        require(len(rx) == 1 and int(rx[0][2], 16) == 0x400d0020,
                "expected one RX LOAD at 0x400d0020, got:\n" + programs)
        require(len(rw) == 1 and int(rw[0][2], 16) == 0x3ffb0000,
                "expected one RW LOAD at 0x3ffb0000, got:\n" + programs)
        require(len(rx) + len(rw) + len(ronly) == len(loads),
                "a LOAD carries permissions other than R, R E or RW:\n"
                + programs)
        require(len(ronly) <= 1, "more than one R-only LOAD:\n" + programs)
        require(int(rw[0][2], 16) == int(rw[0][3], 16),
                "the ESP32 RW LOAD has PhysAddr != VirtAddr; the "
                "bootloader copies the DRAM segment from its own "
                "address:\n" + programs)
        rodata_addr, rodata_size = section_span(exe).get(".rodata", (0, 0))
        require(rodata_addr == 0x3f400020,
                "readelf -S puts .rodata at 0x%x, expected 0x3f400020 "
                "(DROM)" % rodata_addr)
        # The IDF bootloader reads esp_app_desc_t from the first bytes of
        # the DROM segment and rejects an image without the magic word
        # (measured on the board: "length is too short for app
        # description"). crt0.o emits the descriptor into .app_desc and
        # link.ld KEEPs it first.
        dump = run(["readelf", "-x", ".rodata", exe])
        require(dump.returncode == 0,
                "readelf -x .rodata failed: " + dump.stderr.strip())
        require(re.search(r"0x3f400020\s+3254cdab", dump.stdout,
                          re.IGNORECASE) is not None,
                "the DROM segment does not start with the esp_app_desc_t "
                "magic 0xABCD5432:\n" + dump.stdout)
        if rodata_size:
            require(len(ronly) == 1 and int(ronly[0][2], 16) == 0x3f400020,
                    "a non-empty .rodata needs one R LOAD at 0x3f400020:\n"
                    + programs)
        else:
            require(all(int(fields[5], 16) == 0 for fields in ronly),
                    "an empty .rodata still produced a non-empty R LOAD:\n"
                    + programs)
    else:
        require(len(loads) == 2 and len(rx) == 1 and len(rw) == 1,
                "expected one RX and one RW LOAD segment, got:\n" + programs)

        # The linker script must load .data at its LMA, not in place:
        # with PhysAddr == VirtAddr the copy in crt0 would read
        # unrelated memory.
        require(load_start != data_start,
                ".data is loaded in place: no copy is proven")
        require(any(int(fields[2], 16) == data_start
                    and int(fields[3], 16) == load_start for fields in rw),
                "no RW LOAD maps PhysAddr __data_load_start 0x%x to "
                "VirtAddr __data_start 0x%x:\n" % (load_start, data_start)
                + programs)

    dis = dis_for(spec)
    proc = run([dis, "-d", exe])
    require(proc.returncode == 0, "%s -d failed: %s"
            % (dis, proc.stderr.strip()))
    text = proc.stdout

    if spec["arch"] == "riscv32":
        # RISC-V: jal/call into main, lbu/sb for .data copy, sb zero
        # for .bss zeroing, no ecall, no soft-float/libgcc helpers.
        require(re.search(r"\b(?:jal|call)\s+.*<main>", text) is not None,
                "the disassembly has no call into main:\n" + text)
        start_body = text.split("<main>")[0]
        require(re.search(r"\blbu\b", start_body) is not None
                and re.search(r"\bsb\b", start_body) is not None,
                "_start has no .data copy loop:\n" + start_body)
        require(re.search(r"\bsb\s+zero\b", start_body) is not None,
                "_start has no .bss zeroing loop:\n" + start_body)
        require(re.search(r"\becall\b", text) is None,
                "the disassembly calls ecall, which a bare target cannot have")
        for helper in ("__adddf3", "__mulsf3", "__divdf3", "__floatdidf",
                       "__truncdfsf2", "__udivdi3", "__umoddi3", "__multi3"):
            require(helper not in text,
                    "the disassembly references " + helper)
    elif spec["arch"] == "xtensa":
        # Xtensa/ESP32 (call0): call0 into main, l8ui/s8i in the .data
        # copy loop, s8i a0 for the .bss zeroing loop, rsil masking, the
        # wsr.cpenable/rsync that enable the LX6 FPU before the first
        # rfr, and no syscall/entry/retw or soft-float/libgcc helper.
        # xtensa objdump prints target addresses without a 0x prefix.
        require(re.search(r"\bcall0\s+(?:0x)?[0-9a-fA-F]+\s+<main>", text)
                is not None,
                "the disassembly has no call0 into main:\n" + text)
        start_body = text.split("<main>")[0]
        require(re.search(r"\bl8ui\b", start_body) is not None
                and re.search(r"\bs8i\b", start_body) is not None,
                "_start has no .data copy loop:\n" + start_body)
        require(re.search(r"\bs8i\s+a0\b", start_body) is not None,
                "_start has no .bss zeroing loop:\n" + start_body)
        require(re.search(r"\brsil\b", start_body) is not None,
                "_start does not mask interrupts with rsil:\n" + start_body)
        require(re.search(r"\bwsr\.cpenable\b", text) is not None,
                "the disassembly never enables the FPU coprocessor:\n"
                + text)
        require(re.search(r"\brsync\b", text) is not None,
                "the disassembly has no rsync after wsr.cpenable:\n" + text)
        for pattern, mnemonic in ((r"\bsyscall\b", "syscall"),
                                  (r"\bentry\b", "entry"),
                                  (r"\bretw\b", "retw")):
            require(re.search(pattern, text) is None,
                    "the disassembly has %s, which a call0 bare target "
                    "cannot have" % mnemonic)
        for helper in ("__adddf3", "__mulsf3", "__divdf3", "__floatdidf",
                       "__truncdfsf2", "__udivdi3", "__umoddi3", "__multi3"):
            require(helper not in text,
                    "the disassembly references " + helper)
    else:
        # AArch64: bl into main, ldrb/strb for .data copy, strb wzr
        # for .bss zeroing, no svc, no aarch64/ti helpers.
        require(re.search(r"\bbl\s+0x[0-9a-fA-F]+\s+<main>", text) is not None
                or "bl main" in text,
                "the disassembly has no call into main:\n" + text)
        start_body = text.split("<main>")[0]
        require(re.search(r"\bldrb\b", start_body) is not None
                and re.search(r"\bstrb\b", start_body) is not None,
                "_start has no .data copy loop:\n" + start_body)
        require(re.search(r"\bstrb\s+wzr\b", start_body) is not None,
                "_start has no .bss zeroing loop:\n" + start_body)
        require(re.search(r"\bsvc\b", text) is None,
                "the disassembly calls svc, which a bare target cannot have")
        for helper in ("__aarch64_", "__udivti3", "__umodti3", "__multi3"):
            require(helper not in text,
                    "the disassembly references " + helper)

    proc = run(["nm", "-u", exe])
    require(proc.returncode == 0, "nm -u failed: " + proc.stderr.strip())
    require(not proc.stdout.strip(),
            "undefined symbols remain:\n" + proc.stdout)
    print("PASS %s: the bare fixture is a static %s executable, Entry == "
          "_start (0x%x), .data/.bss present, no RWX/RWE segment, call "
          "main, no syscall trap and no libgcc helpers, nm -u empty"
          % (spec["name"], spec["machine"], entry))


def bare_check(spec):
    """The bare acceptance: no goose, no chroot, no math and no apps.
    It checks the prebuilt target archive, links the fixture through
    run.py (which does not execute a bare fixture), checks the ELF and,
    when the target names a system emulator, runs the fixture under it.
    AArch64 has no system emulator in its spec and stops after the ELF.
    """
    lib_dir = targets.libc_dir(spec["name"])
    for name in ("libgs_c.a", "crt0.o", "libgs_c.sym", "link.ld"):
        path = os.path.join(lib_dir, name)
        require(os.path.isfile(path),
                "missing " + path + "; build the library first "
                "(cmake -B build)")
    print("PASS %s: libgs_c.a, crt0.o, libgs_c.sym and link.ld are in %s"
          % (spec["name"], lib_dir))
    check_bare_archive(lib_dir, spec)
    check_bare_manifest(lib_dir, spec)
    # -Wl,-e,_start in the program profile overrides ENTRY(_start) when
    # both are present, so the entry check on the artifact cannot observe
    # the script's own ENTRY. Read the script itself as the one place
    # that proves the intended entry.
    with open(os.path.join(lib_dir, "link.ld")) as stream:
        linker_script = stream.read()
    require(re.search(r"ENTRY\s*\(\s*_start\s*\)", linker_script) is not None,
            "link.ld has no ENTRY(_start)")
    fixture = BARE_FIXTURES.get(spec["name"])
    require(fixture is not None,
            "no bare fixture is defined for target " + spec["name"])
    with tempfile.TemporaryDirectory(prefix="gs-bare-") as tmp:
        exe = os.path.join(tmp, fixture)
        proc = run([sys.executable, RUN, "--fixture", fixture,
                    "--target", spec["name"], "--exe", exe, "--check-elf"],
                   timeout=600)
        require(proc.returncode == 0,
                "%s build failed:\n%s%s" % (fixture, proc.stdout, proc.stderr))
        print(proc.stdout, end="")
        check_bare_program(exe, spec)
        check_bare_run(exe, tmp, spec)
    print("PASS freestanding acceptance")
    return 0


def check_bare_run(exe, tmp, spec):
    """Run the bare fixture under the target's system emulator, if its
    spec names one. The fixture prints "ok bare32\n" to the 16550 UART
    and writes 0x5555 to sifive_test to exit 0; a target without a
    system emulator (aarch64-none) skips this step, and its spec is the
    only reason to."""
    qemu = spec.get("qemu", "")
    if not qemu.startswith("qemu-system"):
        return
    proc = run([qemu, "-machine", "virt", "-bios", "none",
                "-kernel", exe, "-nographic"], cwd=tmp, timeout=60)
    require(proc.returncode == 0,
            "%s under %s exited %d:\n%s%s"
            % (os.path.basename(exe), qemu, proc.returncode,
               proc.stdout, proc.stderr))
    # A green run must not hide QEMU diagnostics; the UART contract is
    # byte-exact stdout and an empty stderr.
    require(not proc.stderr.strip(),
            "%s under %s wrote stderr:\n%s"
            % (os.path.basename(exe), qemu, proc.stderr))
    require(proc.stdout == "ok bare32\n",
            "%s stdout %r != %r" % (os.path.basename(exe), proc.stdout,
                                    "ok bare32\n"))
    print("PASS %s under %s: ok bare32" % (os.path.basename(exe), qemu))


def defined_symbols(path):
    proc = run(["nm", "-g", "--defined-only", path])
    require(proc.returncode == 0, "nm --defined-only failed: " + proc.stderr)
    names = set()
    for line in proc.stdout.splitlines():
        fields = line.split()
        if len(fields) >= 3:
            names.add(fields[2])
    return names


# Link-end/bss-boundary markers the target's linker emits as globals
# but the manifest (correctly) does not name: link artifacts, not
# library symbols. Provenance: nm -g --defined-only on the real
# aarch64-linux links of this profile (2026-11-28) - x86-64's ld
# leaves these anonymous or local, aarch64's bfd writes the extra
# spellings. A target absent from this map gets no extra.
EXPECTED_MANIFEST_EXTRA = {
    "aarch64-linux": {
        "__bss_start__",   # start of the .bss block
        "__bss_end__",     # end of the .bss block
        "__end__",         # end of the data image (program break)
        "_bss_end__",      # legacy spelling of the .bss end
    },
}


def check_manifest(path, sym_path, spec):
    with open(sym_path) as f:
        manifest = {line.strip() for line in f if line.strip()}
    extra = defined_symbols(path) - manifest
    allowed = {"_start", "main", "environ", "__bss_start", "__data_start",
               "_edata", "_end"}
    allowed |= EXPECTED_MANIFEST_EXTRA.get(spec["name"], set())
    extra = {name for name in extra if name not in allowed
             and not name.startswith("gs_")
             and not name.endswith("_g")}
    require(not extra, "symbols not from libgs_c: " + ", ".join(sorted(extra)))


def check_markers(path):
    text = run(["nm", "-a", path]).stdout
    for marker in ("__libc_start_main", "__tls_get_addr", "_dl_", "GLIBC_"):
        require(marker not in text, "glibc marker in binary: " + marker)


def chroot_route_refused(proc):
    """True only when the route tools themselves said no: lines with the
    concrete prefixes unshare: and chroot: (Operation not permitted is
    the usual reason). A payload that merely printed one of these words
    while failing on its own must not trigger the sudo retry."""
    if proc.returncode == 0:
        return False
    for line in proc.stderr.splitlines():
        if line.startswith("unshare:"):
            return True
        if line.startswith("chroot:") and "Operation not permitted" in line:
            return True
    return False


def chroot_run(path, tmp, spec):
    """Copy the binary into an empty root and run it there.

    GS_POSIX_MARKER rides in the environment: chroot keeps the caller's
    environment, sudo resets it, so the fallback re-plants the marker
    with sudo env. A target that cannot run natively needs its emulator
    inside the root too: the static qemu is copied in and becomes the
    interpreter of the chrooted command. unshare -r is tried first (no
    password), sudo chroot as the fallback; which() decides which route
    exists, and a machine with neither fails with a message, not a
    traceback.
    """
    root = os.path.join(tmp, "root")
    os.makedirs(root, exist_ok=True)
    name = os.path.basename(path)
    target = os.path.join(root, name)
    shutil.copy2(path, target)
    prefix = []
    qemu = chroot_qemu(spec)
    if qemu:
        shutil.copy2(qemu, os.path.join(root, os.path.basename(qemu)))
        prefix = ["/" + os.path.basename(qemu)]
    env = dict(os.environ)
    env["GS_POSIX_MARKER"] = "gs-posix"
    proc = None
    # The payload runs under sh, not as the namespace's pid 1: the
    # kernel refuses the default action of a fatal signal for pid 1,
    # so a binary that dies on a trap (or a segfault) would hang the
    # chroot run until the timeout instead of reporting its death
    # through sh's exit status.
    if shutil.which("unshare"):
        proc = run(["unshare", "-r", "-m", "-p", "-f", "sh", "-c", '"$@"',
                    "--", "chroot", root] + prefix + ["/" + name],
                   env=env, stdin=subprocess.DEVNULL, timeout=60)
    if proc is None or chroot_route_refused(proc):
        if not shutil.which("sudo"):
            raise RuntimeError("no chroot path: neither the unshare "
                               "-r -m -p -f route nor the sudo chroot "
                               "fallback is available (fail, not skip)")
        proc = run(["sudo", "env", "GS_POSIX_MARKER=gs-posix", "chroot",
                    root] + prefix + ["/" + name], timeout=60, stdin=subprocess.DEVNULL)
    return proc


def check_chroot(path, expected, tmp, spec):
    name = os.path.basename(path)
    proc = chroot_run(path, tmp, spec)
    require(proc.returncode == 0, "%s in chroot exited %d:\n%s%s"
            % (name, proc.returncode, proc.stdout, proc.stderr))
    require(proc.stdout == expected, "%s chroot stdout %r != %r"
            % (name, proc.stdout, expected))


def posix_expected_lines(expected_groups):
    """The expected ok-line set: the union of the group lines plus the
    final line the fixture prints after every group passes."""
    expected = set()
    for lines in expected_groups.values():
        expected.update(lines)
    expected.add(POSIX_SELFTEST_FINAL)
    return expected


def check_posix_ok_lines(name, proc, expected):
    """The symmetric set comparison of one posix_selftest run: a missing
    symbol line and a stray or misspelled ok-line both fail, so the
    POSIX_SYMBOLS literals cannot drift from what the fixture actually
    prints. Exit 0 already proves no FAIL line was printed; the final
    line rides in the expected set."""
    require(proc.returncode == 0,
            "%s exited %d:\n%s%s"
            % (name, proc.returncode, proc.stdout, proc.stderr))
    actual = {line for line in proc.stdout.splitlines()
              if line.startswith("ok ")}
    missing = sorted(expected - actual)
    extra = sorted(actual - expected)
    require(not missing, "%s missing ok-lines: %s"
            % (name, ", ".join(missing)))
    require(not extra, "%s unexpected ok-lines: %s"
            % (name, ", ".join(extra)))


def check_posix_selftest(exe, tmp, spec):
    """Run posix_selftest in chroot and compare its ok-lines as a set
    against POSIX_SYMBOLS_CHROOT (the full set minus the full-only
    lines; today the two sets are equal)."""
    proc = chroot_run(exe, tmp, spec)
    check_posix_ok_lines("posix_selftest (chroot)", proc,
                         posix_expected_lines(POSIX_SYMBOLS_CHROOT))


def check_posix_selftest_full(exe, tmp, spec):
    """The mandatory non-chroot run of posix_selftest, compared against
    the full POSIX_SYMBOLS: x86-64 executes directly, aarch64 through
    run.py's qemu prefix. The fixture's temp files land in tmp, and the
    GS_POSIX_MARKER the getenv line reads is planted in the environment
    the way chroot_run plants it for the chrooted run."""
    env = dict(os.environ)
    env["GS_POSIX_MARKER"] = "gs-posix"
    master, slave = pty.openpty()
    try:
        completed = subprocess.run(
            fixture_run.qemu_prefix(spec["name"]) + [exe],
            cwd=tmp, env=env, stdin=slave,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, timeout=120)
    finally:
        os.close(master)
        os.close(slave)
    expected = posix_expected_lines(POSIX_SYMBOLS)
    # The optional DNS line is expected only when the gate itself runs
    # with GS_LIBC_S7_DNS=1; the fixture prints it only then, and only
    # when a real query succeeds.
    if os.environ.get("GS_LIBC_S7_DNS") != "1":
        expected.discard("ok net: dns optional")
    check_posix_ok_lines("posix_selftest (full)", completed, expected)


def check_strace(path, tmp, spec):
    """strace the run and refuse any successful open of a system library.

    A missing strace is a gate failure: strace is in required_tools, so
    this fails up front in main(), and the check itself never skips. For
    a cross target the traced command is the static qemu with the program
    in its argv ([qemu, path]): the static emulator keeps the trace free
    of the host loader's own opens, and "started" flips when the execve
    line carries the program's path there. If the trace never names the
    program the check fails too - a vacuous pass is not a pass."""
    prefix = []
    if spec["qemu"]:
        prefix = [chroot_qemu(spec)]
    # -s 4096: strace cuts every non-filename string at 32 bytes by
    # default, and the cross run names the program in qemu's argv - a
    # gate path like /tmp/gs-check-XXXXXXXX/t_app_threads is longer.
    proc = run(["strace", "-f", "-s", "4096", "-e",
                "trace=openat,execve"] + prefix + [path],
               cwd=tmp, timeout=60)
    # strace -f prints a pid prefix only once it follows more than one
    # thread: "1234  ...", "[pid 1234] ...", or nothing for the traced root.
    # Our opens are openat(AT_FDCWD, "/lib/..."), which the old pattern
    # missed. The trace starts with the program's own execve (for a cross
    # target: the qemu execve naming it in argv), so all opens after it
    # belong to the program.
    bad = re.compile(r'openat\((?:AT_FDCWD,\s*)?"/(?:lib|usr/lib)')
    prog = os.path.realpath(path)
    started = False
    for line in (proc.stdout + proc.stderr).splitlines():
        rest = re.sub(r'^(?:\[pid\s+\d+\]|\d+)\s+', "", line)
        if rest.startswith("execve(") and (path in rest or prog in rest):
            started = True
            continue
        if started and bad.search(rest) and "= -1" not in rest:
            raise RuntimeError("program opened a system library: " + line)
    # A trace that never named the program in any execve argv proves
    # nothing: the gate must fail, not pass vacuously. (path as given
    # and its realpath both match, so a symlinked TMPDIR cannot hide
    # the run.)
    require(started, "strace never reported the execve of " + path
            + " in argv: the system-library check did not run")


def check_program(goose, path, expected, sym, tmp, spec):
    check_elf(path, spec)
    check_manifest(path, sym, spec)
    check_markers(path)
    check_chroot(path, expected, tmp, spec)
    check_strace(path, tmp, spec)


def dry_run_check(goose, tmp, spec):
    probe = os.path.join(tmp, "probe.goose")
    with open(probe, "w") as f:
        f.write("fn main() {}\n")
    env = dict(os.environ)
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    proc = run([goose, "build", "--freestanding", "--target", spec["name"],
                "--dry-run", probe], cwd=tmp, env=env)
    require(proc.returncode == 0, "dry-run failed:\n" + proc.stdout + proc.stderr)
    out = proc.stdout + proc.stderr
    for fragment in ("-nostdlib", "-static", "-no-pie", "_start",
                     "crt0.o", "libgs_c.a", "-ffunction-sections",
                     "-Wl,--gc-sections"):
        require(fragment in out, "dry-run lacks " + fragment)
    for lib in ("-lm", "-pthread", "-ldl"):
        require(lib not in out, "dry-run still links " + lib)


def fixtures_check(spec):
    for fixture in FIXTURES:
        env = dict(os.environ)
        if fixture == "t_time":
            env["GS_TEST_ENV"] = "1"
        proc = run([sys.executable, RUN, "--fixture", fixture,
                    "--check-elf", "--target", spec["name"]],
                   env=env, timeout=300)
        require(proc.returncode == 0, "%s failed:\n%s%s"
                % (fixture, proc.stdout, proc.stderr))


def selftest_check(tmp, spec):
    """Build the SELFTEST fixtures via run.py --exe and run them in chroot.

    posix_selftest runs twice: in chroot against POSIX_SYMBOLS_CHROOT
    (check_posix_selftest) and without chroot against the full
    POSIX_SYMBOLS (check_posix_selftest_full) - the split the dual
    expected sets exist for. The other entries compare byte-exact
    against SELFTEST_OUTPUT. Both comparisons cover stdout and exit
    code. The export mode of run.py leaves the binary in hand (bare):
    it is machine-checked here, against the target, before it runs."""
    for name in SELFTEST:
        exe = os.path.join(tmp, name)
        proc = run([sys.executable, RUN, "--fixture", name, "--exe", exe,
                    "--target", spec["name"]], timeout=300)
        require(proc.returncode == 0, "%s failed:\n%s%s"
                % (name, proc.stdout, proc.stderr))
        require(fixture_run.elf_machine_ok(exe, spec["name"]),
                "%s: ELF e_machine is not %s, the machine of target %s"
                % (name, spec["elf_machine"], spec["name"]))
        if name == "posix_selftest":
            check_posix_selftest(exe, tmp, spec)
            print("PASS %s (chroot)" % name)
            check_posix_selftest_full(exe, tmp, spec)
            print("PASS %s (full)" % name)
        else:
            check_chroot(exe, SELFTEST_OUTPUT[name], tmp, spec)
            print("PASS %s" % name)


def stack_reserve_check(goose, tmp, spec):
    src = os.path.join(HERE, "t_stack_reserve.goose")
    default = build_app(goose, tmp, "t_stack_reserve", spec)
    prefix = fixture_run.qemu_prefix(spec["name"])
    proc = run(["bash", "-c", 'ulimit -v 262144; exec "$@"', "--"]
               + prefix + [default], cwd=tmp, timeout=60)
    require(proc.returncode == 0 and proc.stdout.strip() == "3",
            "default stack reserve under ulimit failed:\n%s%s"
            % (proc.stdout, proc.stderr))

    small = os.path.join(tmp, "t_stack_reserve_64k")
    env = dict(os.environ)
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    proc = run([goose, "build", "--freestanding", "--target", spec["name"],
                "--stack-reserve", "64K", "-o", small, src], cwd=tmp, env=env)
    require(proc.returncode == 0, "64K build failed:\n" + proc.stdout + proc.stderr)
    proc = run(["bash", "-c", 'ulimit -v 262144; exec "$@"', "--"]
               + prefix + [small], cwd=tmp, timeout=60)
    require(proc.returncode == 1 and
            "data stack overflow" in proc.stderr and
            "64 KB" in proc.stderr,
            "64K overflow not reported:\n%s%s" % (proc.stdout, proc.stderr))
    overflow = next((line for line in proc.stderr.splitlines()
                     if "stack overflow" in line), "").strip()
    print("stack reserve measured under 'ulimit -v 262144': the default "
          "reserve holds, a 64K build reports: " + overflow)

    proc = run([goose, "build", "--freestanding", "--target", spec["name"],
                "--stack-reserve", "300T", src], cwd=tmp, env=env)
    require(proc.returncode == 1 and "300T" in proc.stderr,
            "300T was not rejected:\n" + proc.stdout + proc.stderr)


def profile_check():
    """run.py --profile: the freestanding flags and every refusal.
    The profile case walks the whole table itself, so it is run once,
    not once per --target."""
    proc = run([sys.executable, RUN, "--profile"], timeout=1200)
    require(proc.returncode == 0,
            "--profile failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")


def abi_check():
    """abi_test.py: the per-target ABI surface of the headers, wired
    into the automated gate so it cannot rot between manual runs. It
    prints its own PASS lines when run directly (the CI job step);
    the acceptance forwards nothing, so the gate's PASS count stays
    exactly what it was: silence here means three probes green."""
    proc = run([sys.executable, os.path.join(HERE, "abi_test.py")],
               timeout=600)
    require(proc.returncode == 0,
            "abi probe failed:\n%s%s" % (proc.stdout, proc.stderr))


def compile_runtime_check(spec):
    """run.py --compile-runtime: the runtime compiles against our headers."""
    proc = run([sys.executable, RUN, "--compile-runtime",
                "--target", spec["name"]], timeout=1200)
    require(proc.returncode == 0,
            "--compile-runtime failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")


def mathcheck_selftest_check():
    """The comparator's boundary rules and the case-count gate, probed
    on synthetic pairs before the full corpus run below."""
    proc = run([sys.executable,
                os.path.join(HERE, "mathcheck_selftest.py")], timeout=300)
    require(proc.returncode == 0,
            "mathcheck self-test failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")


def math_accuracy_check(tmp, spec):
    """The math gate: run.py builds the three accuracy variants,
    mathcheck.py compares them with the baseline of the target (every
    target's baseline file is math_ulp_baseline.<target>.txt, the
    table's default included, and the case counts take the same suffix)."""
    out = os.path.join(tmp, "math")
    proc = run([sys.executable, RUN, "--math-accuracy", "--out", out,
                "--target", spec["name"]], timeout=1800)
    require(proc.returncode == 0,
            "--math-accuracy failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")
    proc = run([sys.executable, os.path.join(HERE, "mathcheck.py"),
                "--out", out, "--target", spec["name"], "--check"],
               timeout=300)
    require(proc.returncode == 0,
            "math accuracy check failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=os.path.join(BUILD, "goose"),
                        help="the goose compiler (default build/goose)")
    parser.add_argument("--target", metavar="NAME",
                        default=targets.default_target(),
                        help="build target from the generated table "
                             "(default: the table's default target)")
    args = parser.parse_args(argv)
    if args.target not in targets.TARGETS:
        return fail("unknown target: %s; the table holds: %s"
                    % (args.target, ", ".join(sorted(targets.TARGETS))))
    spec = targets.TARGETS[args.target]
    # A bare target's crt0 field is a linker-script flag, not the object
    # name: that is the table's marker for "the library's own target,
    # not a target goose or the fixtures run programs on". It dispatches
    # to its own section before the gates that need build/goose, a
    # manifest, qemu, chroot, math or the apps. The os is the predicate
    # now that os=windows carries a link flag there too (run.py:
    # is_bare).
    bare = spec["os"] == "none"
    tools = bare_tools(spec) if bare else required_tools(spec)
    missing = [tool for tool in tools if not shutil.which(tool)]
    if missing:
        return fail("missing required tools for target %s: %s (the gate "
                    "fails on them, it does not skip past them)"
                    % (args.target, ", ".join(missing)))
    if bare and os.path.abspath(args.exe) != os.path.join(BUILD, "goose"):
        return fail("--exe is not used with a bare target: its section "
                    "builds no goose program")
    if bare:
        try:
            return bare_check(spec)
        except RuntimeError as e:
            return fail(str(e))
    if spec["os"] == "windows":
        # The windows stage check: no goose program gate yet (the
        # driver stage is S9), only the library, the image and the
        # wine run of the fixtures implemented so far.
        try:
            return windows_check(spec)
        except RuntimeError as e:
            return fail(str(e))
    try:
        require(os.path.abspath(args.exe) == os.path.join(BUILD, "goose"),
                "--exe must be build/goose for the freestanding gates; "
                "run.py drives the profile, runtime and math gates with "
                "build/goose, and the math gate also depends on the "
                "target's libgs_c.a and crt0.o under build/libgs_c/<target>")
        goose = os.path.abspath(args.exe)
        if not os.path.isfile(goose):
            return fail("missing compiler: " + goose)
        sym = os.path.join(targets.libc_dir(spec["name"]), "libgs_c.sym")
        if not os.path.isfile(sym):
            return fail("missing manifest: " + sym)
        uncovered = sorted(
            f[:-6] for f in os.listdir(HERE)
            if f.startswith("t_app_") and f.endswith(".goose")
            and f[:-6] not in APP_OUTPUT)
        require(not uncovered,
                "t_app_*.goose without a run.py GOOSE_EXPECTED entry: "
                + ", ".join(uncovered))
        abi_check()
        profile_check()
        compile_runtime_check(spec)
        fixtures_check(spec)
        with tempfile.TemporaryDirectory(prefix="gs-check-") as tmp:
            dry_run_check(goose, tmp, spec)
            for stem in APPS:
                path = build_app(goose, tmp, stem, spec)
                check_program(goose, path, APP_OUTPUT[stem], sym, tmp, spec)
                print("PASS " + stem)
            stack_reserve_check(goose, tmp, spec)
            print("PASS stack reserve")
            selftest_check(tmp, spec)
            mathcheck_selftest_check()
            math_accuracy_check(tmp, spec)
        print("PASS freestanding acceptance")
        return 0
    except RuntimeError as e:
        return fail(str(e))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
