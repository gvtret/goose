#!/usr/bin/env python3
"""Harness for the freestanding libgs_c fixtures.

A fixture is a C program linked without the system libc: the program
object, crt0.o and libgs_c.a from the build tree's directory of the
requested target (--target, default test/freestanding/targets.py:
default_target; libc_dir keeps the pre-target flat layout as a
fall-back for x86_64-linux). Flags, the compiler, and how the binary
runs (directly, under the target's qemu, or - for os=windows - under
wine with its own WINEPREFIX) all come from the same generated table.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import targets

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.join(ROOT, "build")
LIBGS_INCLUDE = os.path.join(ROOT, "src", "libgs_c", "include")

# Where the import DLLs of an os=windows target come from when
# $import_dlls_dir_env is unset (design S8 4.15: the Wine DLLs).
WIN_DLL_DIR_DEFAULT = "/usr/lib/x86_64-linux-gnu/wine/x86_64-windows"

# The host compiler: $CC as always for the default target and for the
# hosted reference builds; a cross target compiles with its table's
# default_cc (cc_for), never with whatever cc a shell happens to hold.
HOST_CC = os.environ.get("CC", "cc")


def spec_for(target):
    """A target's entry from the generated table; an unknown name is a
    failure, not a fall-through to the default."""
    spec = targets.TARGETS.get(target)
    if spec is None:
        raise RuntimeError("unknown target: %s; the table holds: %s"
                           % (target, ", ".join(sorted(targets.TARGETS))))
    return spec


def is_bare(spec):
    """A target with no machine to run on: os none. The historical
    marker was the crt0 field being a linker-script flag rather than
    the object name, but os=windows carries a link flag there too and
    still runs (under wine), so the os is the predicate now."""
    return spec["os"] == "none"


def program_target(target):
    """The spec of a target the harness may build and run programs for.
    The bare-metal entry is the library's own target: its crt0 field is
    a linker-script flag, not an object the fixture link can name."""
    spec = spec_for(target)
    if is_bare(spec):
        raise RuntimeError("target %s is a bare-metal target: the harness "
                           "builds programs only" % target)
    return spec


def cc_for(target):
    """The compiler of a target: $CC still chooses for the table's
    default target (the historical behaviour the hosted gates rely on),
    every other target builds with its own default_cc."""
    spec = spec_for(target)
    if target == targets.default_target():
        return HOST_CC
    return spec["default_cc"]


def flags_for(target):
    """(compile flags, link flags) of a target, from the generated table.
    The harness builds programs, so it takes the profile's program
    flags - not the library's -Wall/-Wextra set - and pins the standard.
    This is the Global Constraints flag list, as data."""
    spec = spec_for(target)
    return (["-std=c11"] + list(spec["program_cflags"]),
            list(spec["program_link_flags"]))


def qemu_prefix(target):
    """[qemu] when the target cannot run natively, [] when it can."""
    qemu = spec_for(target)["qemu"]
    return [qemu] if qemu else []


def import_dll_paths(spec):
    """The import DLLs of an os=windows target, as absolute paths:
    $import_dlls_dir_env (default: the Wine path above) joined with the
    target's import_dlls. Empty for a target that imports nothing."""
    env_name = spec.get("import_dlls_dir_env", "")
    if not env_name or not spec.get("import_dlls"):
        return []
    base = os.environ.get(env_name) or WIN_DLL_DIR_DEFAULT
    return [os.path.join(base, dll) for dll in spec["import_dlls"]]


def elf_machine_ok(path, target):
    """True when path's image machine matches the target. An ELF target
    compares the numeric e_machine - bytes 18-19 of the ELF header,
    little-endian, the way libc_discover_test.py reads them - never
    readelf's textual Machine:, which belongs to the binutils version.
    An os=windows target carries the "pe" sentinel and compares the
    PE image: the MZ header, the PE signature at the offset the e_lfanew
    field names, and the COFF machine (0x8664 for PE32+ x86-64). A file
    that cannot be read or matches neither format fails, silently:
    callers own the wording."""
    expected = spec_for(target)["elf_machine"]
    try:
        with open(path, "rb") as f:
            head = f.read(0x10000)
    except OSError:
        return False
    if expected == "pe":
        if len(head) < 0x40 or head[:2] != b"MZ":
            return False
        pe_off = int.from_bytes(head[0x3c:0x40], "little")
        if pe_off + 6 > len(head) or head[pe_off:pe_off + 4] != b"PE\x00\x00":
            return False
        return int.from_bytes(head[pe_off + 4:pe_off + 6], "little") == 0x8664
    expected = int(expected, 16)
    if len(head) < 20 or head[:4] != b"\x7fELF":
        return False
    return (head[18] | (head[19] << 8)) == expected


# stdout each fixture is expected to produce; a fixture not listed here
# only has to exit 0.
EXPECTED = {
    "t_hello": "ok hello\n",
    "t_tls": "ok tls\n",
    "t_mem": "ok mem\n",
    "t_file": "ok file\n",
    "t_stdio": "ok stdio\n",
    "t_printf": "ok printf\n",
    "t_dir": "ok dir\n",
    "t_setjmp": "ok setjmp\n",
    "t_time": "ok time\n",
    "t_signal": "ok signal\n",
    "t_thread": "ok thread\n",
    "t_sync": "ok sync\n",
    "t_stackattr": "ok stackattr\n",
    "t_math": "ok math\n",
    "t_forexit": "",
}

# The windows fixtures print their own lines where the program differs
# under GS_TARGET_WINDOWS (t_hello has no write() until the stdio task
# lands): the per-target override of EXPECTED.
WINDOWS_EXPECTED = {
    "t_hello": "ok windows: hello\n",
    "t_mem": "ok mem\nok windows: fd churn\n",
    "t_dir": "ok windows: unicode path\nok dir\n",
    "t_setjmp": "ok setjmp\nok windows: setjmp\n",
    "t_time": "ok time\nok windows: time\n",
    "t_thread": "ok thread\nok windows: pthread exit\nok windows: exit-flush",
    "t_tls": "ok windows: tls\n",
}

GOOSE_EXPECTED = {
    "t_app_io": "ok app-io\n",
    "t_app_threads": "ok app-threads\n",
    "t_app_math": "ok app-math\n",
}

def _sysroot_include(cc, internal):
    """The compiler's system include directory when its internal
    freestanding headers are shims: mingw-w64's stddef.h, stdarg.h and
    stdint.h end in #include_next and are completed by the sysroot
    copy. Parsed from the compiler's own -E -v search list (the entry
    after the internal include and include-fixed); None when the
    internal headers are self-contained, as on the Linux and aarch64
    compilers."""
    try:
        with open(os.path.join(internal, "stddef.h")) as f:
            if "#include_next" not in f.read(4096):
                return None
    except OSError:
        return None
    proc = run_cmd([cc, "-xc", "-E", "-v", "-"], timeout=60, input="",
                   capture_output=True, text=True)
    lines = (proc.stdout + proc.stderr).splitlines()
    try:
        start = lines.index("#include <...> search starts here:") + 1
    except ValueError:
        raise RuntimeError("cannot read the include search list of " + cc)
    for line in lines[start:]:
        if line.startswith("End of search list"):
            break
        directory = line.strip()
        if directory and directory != internal \
                and not directory.endswith("include-fixed"):
            return directory
    raise RuntimeError("no system include directory completes the "
                       "#include_next chain of " + cc)


_include_flags = {}


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def run_cmd(cmd, timeout=60, what=None, **kwargs):
    """subprocess.run with a timeout. A hang raises RuntimeError
    ("<what> timed out after Ns") instead of TimeoutExpired, and a
    program that is not in PATH raises RuntimeError ("<tool> is not
    installed") instead of FileNotFoundError, so callers print FAIL
    rather than a traceback: the harness fails on a missing tool, it
    never skips past one."""
    try:
        return subprocess.run(cmd, timeout=timeout, **kwargs)
    except FileNotFoundError:
        raise RuntimeError("%s is not installed"
                           % os.path.basename(str(cmd[0]))) from None
    except subprocess.TimeoutExpired:
        if what is None:
            what = " ".join(os.path.basename(str(part)) for part in cmd[:2])
        raise RuntimeError("%s timed out after %ds" % (what, timeout)) from None


def include_flags(cc):
    """The compiler's internal headers (stddef.h, stdarg.h) and ours.
    Keyed by compiler: a cross target reads its own internal include
    directory, never the host cc's. A compiler whose internal headers
    are shims (mingw-w64) also gets the sysroot directory that
    completes its #include_next chain, after ours: our public headers
    keep shadowing the system ones (stdio.h and the rest)."""
    if cc not in _include_flags:
        proc = run_cmd([cc, "-print-file-name=include"], timeout=60,
                       capture_output=True, text=True)
        if proc.returncode != 0 or not os.path.isdir(proc.stdout.strip()):
            raise RuntimeError("cannot find the internal include "
                               "directory of " + cc)
        internal = proc.stdout.strip()
        flags = ["-nostdinc", "-isystem", internal, "-isystem", LIBGS_INCLUDE]
        sysroot = _sysroot_include(cc, internal)
        if sysroot:
            flags += ["-isystem", sysroot]
        _include_flags[cc] = flags
    return _include_flags[cc]


def build(exe, name, target):
    src = os.path.join(HERE, name + ".c")
    if not os.path.exists(src):
        return "no such fixture: " + src
    # A target whose crt0 field is not the plain object name is bare: the
    # field then carries the linker-script flag (aarch64-none), the crt0
    # object keeps its usual name and the link also names the script
    # beside it (controller ruling 1 in the task 12 brief). os=windows
    # carries the entry flag there too but still links the plain object.
    spec = spec_for(target)
    bare = is_bare(spec)
    lib_dir = targets.libc_dir(target)
    crt0 = os.path.join(lib_dir, "crt0.o")
    archive = os.path.join(lib_dir, "libgs_c.a")
    artifacts = [archive, crt0]
    link_ld = os.path.join(lib_dir, "link.ld") if bare else None
    if link_ld:
        artifacts.append(link_ld)
    for artifact in artifacts:
        if not os.path.exists(artifact):
            return ("missing " + artifact +
                    "; build the library first (cmake -B build)")
    cc = cc_for(target)
    cflags, ldflags = flags_for(target)
    # A bare target whose spec names a system emulator (qemu-system-*)
    # has a run path the fixture must compile in: GS_BARE_QEMU selects
    # the UART/sifive_test handshake for riscv32-none. The harness still
    # never executes a bare fixture; check.py runs the qemu command.
    if bare and spec["qemu"].startswith("qemu-system"):
        cflags = cflags + ["-DGS_BARE_QEMU=1"]
    elif bare and target == "esp32-none":
        cflags = cflags + ["-DGS_BARE_ESP32=1"]
    tail = [src, crt0]
    if link_ld:
        tail.append("-Wl,-T," + link_ld)
    # An os=windows target links its import DLLs directly (design S8
    # 4.15): a missing DLL or directory is a named error, not a
    # mysterious ld failure.
    for dll in import_dll_paths(spec):
        if not os.path.isfile(dll):
            return ("missing import DLL %s; point %s at the directory "
                    "that holds the Wine DLLs"
                    % (dll, spec["import_dlls_dir_env"]))
        tail.append(dll)
    tail += [archive, "-o", exe]
    cmd = [cc] + cflags + include_flags(cc) + ldflags + tail
    proc = run_cmd(cmd, timeout=600, capture_output=True, text=True,
                   what=cc + " build of " + name)
    if proc.returncode != 0:
        return cc + " failed:\n" + proc.stdout + proc.stderr
    return None


def elf_check(exe, target):
    """A freestanding program of its target: the target's image machine,
    and for an ELF no dynamic loader and no shared libraries. An
    os=windows target is a PE: the machine check plus the console
    subsystem wording of `file`."""
    spec = spec_for(target)
    if not elf_machine_ok(exe, target):
        return ("image machine is not %s, the machine of target %s"
                % (spec["elf_machine"], target))
    if spec["os"] == "windows":
        proc = run_cmd(["file", exe], capture_output=True, text=True)
        if proc.returncode != 0:
            return "file failed: " + proc.stderr.strip()
        if "PE32+" not in proc.stdout or "console" not in proc.stdout:
            return "not a PE32+ console executable: " + proc.stdout.strip()
        return None
    proc = run_cmd(["readelf", "-l", "--wide", exe],
                   capture_output=True, text=True)
    if proc.returncode != 0:
        return "readelf -l failed: " + proc.stderr.strip()
    if "INTERP" in proc.stdout:
        return "ELF has an INTERP program header"
    proc = run_cmd(["readelf", "-d", "--wide", exe],
                   capture_output=True, text=True)
    if proc.returncode != 0:
        return "readelf -d failed: " + proc.stderr.strip()
    if "NEEDED" in proc.stdout:
        return "ELF has a NEEDED entry"
    proc = run_cmd(["readelf", "-h", "--wide", exe],
                   capture_output=True, text=True)
    if proc.returncode != 0:
        return "readelf -h failed: " + proc.stderr.strip()
    if "EXEC" not in proc.stdout:
        return "ELF is not a non-PIE executable"
    return None


def wine_env(cwd=None):
    """The environment of a wine run: WINEPREFIX in its own tmp
    directory (never the user's ~/.wine, and never on a drvfs mount,
    where a prefix stalls), win64, all Wine chatter off (the gate
    compares stdout byte-exactly). The caller removes the directory
    after kill_wineserver."""
    prefix = tempfile.mkdtemp(prefix="gs-wineprefix-")
    env = dict(os.environ)
    env["WINEPREFIX"] = prefix
    env["WINEARCH"] = "win64"
    env["WINEDEBUG"] = "-all"
    return env


def wine_prefix(env):
    """The WINEPREFIX wine_env planted, for the caller's cleanup."""
    return env.get("WINEPREFIX")


def kill_wineserver(env):
    """Best-effort `wineserver -k` after a wine run: no stray processes
    outlive the gate. A missing wineserver is not an error here (the
    presence check happens before the run)."""
    ws = shutil.which("wineserver")
    if ws:
        subprocess.run([ws, "-k"], env=env, capture_output=True, timeout=30)


def run_and_check(exe, cwd, name, target):
    """Run a built fixture and enforce exit 0 and EXPECTED[name]. A
    cross target runs through its qemu, as [qemu, exe]; an os=windows
    target through wine, whose prefix and hygiene come from wine_env."""
    spec = spec_for(target)
    # GS_POSIX_MARKER: the environment probe posix_selftest expects; the
    # harness plants the marker, overriding an inherited value.
    env = dict(os.environ)
    env["GS_POSIX_MARKER"] = "gs-posix"
    if spec["os"] == "windows":
        if not shutil.which("wine"):
            raise RuntimeError("wine is not installed: the windows target "
                               "runs its fixtures through wine")
        if not shutil.which("wineserver"):
            raise RuntimeError("wineserver is not installed: the windows "
                               "target runs its fixtures through wine")
        env.update(wine_env(cwd))
    try:
        proc = run_cmd(qemu_prefix(target) + [exe], timeout=60, cwd=cwd,
                       env=env, capture_output=True, text=True,
                       what=name + " run")
    finally:
        if spec["os"] == "windows":
            kill_wineserver(env)
            shutil.rmtree(wine_prefix(env), ignore_errors=True)
    if proc.returncode != 0:
        return fail("%s exited %d: stdout=%r stderr=%r"
                    % (name, proc.returncode, proc.stdout, proc.stderr))
    expected = EXPECTED.get(name)
    if spec["os"] == "windows" and name in WINDOWS_EXPECTED:
        expected = WINDOWS_EXPECTED[name]
    if expected is not None and proc.stdout != expected:
        return fail("%s: stdout %r != %r"
                    % (name, proc.stdout, expected))
    if expected:
        print("PASS %s: %s" % (name, expected.strip()))
    else:
        print("PASS %s: exit 0" % name)
    return 0


def run_fixture(name, check_elf, exe, target):
    src = os.path.join(HERE, name + ".c")
    if not os.path.exists(src):
        return fail("no such fixture: " + src)
    # A bare target has no machine to run on and no qemu: the built
    # binary proves itself through the static checks in check.py only.
    # Skipping the run here is the harness's rule, not a flag a caller
    # can ask for.
    spec = spec_for(target)
    bare = is_bare(spec)
    if exe:
        # Export mode: build to the exact path OUT and keep the binary.
        out_path = os.path.abspath(exe)
        parent = os.path.dirname(out_path)
        os.makedirs(parent, exist_ok=True)
        error = build(out_path, name, target)
        if error:
            return fail(error)
        if check_elf:
            error = elf_check(out_path, target)
            if error:
                return fail(error)
            print("PE: PE32+ console, machine ok"
                  if spec["os"] == "windows"
                  else "ELF: no INTERP, no NEEDED")
        if bare:
            print("PASS %s: static ELF, not executed (bare target)" % name)
            return 0
        return run_and_check(out_path, parent, name, target)
    with tempfile.TemporaryDirectory(prefix="gs-fixture-") as tmp:
        exe_path = os.path.join(tmp, name +
                                (".exe" if spec["os"] == "windows" else ""))
        error = build(exe_path, name, target)
        if error:
            return fail(error)
        if check_elf:
            error = elf_check(exe_path, target)
            if error:
                return fail(error)
            print("PE: PE32+ console, machine ok"
                  if spec["os"] == "windows"
                  else "ELF: no INTERP, no NEEDED")
        if bare:
            print("PASS %s: static ELF, not executed (bare target)" % name)
            return 0
        return run_and_check(exe_path, tmp, name, target)


def compile_only(name, target):
    """Compile a fixture to an object and stop before the link: the
    proof that a fixture body compiles for a target whose libc side
    does not carry its symbols yet (the S8 windows posix_selftest until
    the owning tasks land). The object lands in a tmp directory."""
    src = os.path.join(HERE, name + ".c")
    if not os.path.exists(src):
        return fail("no such fixture: " + src)
    cc = cc_for(target)
    cflags, _ = flags_for(target)
    with tempfile.TemporaryDirectory(prefix="gs-compile-") as tmp:
        obj = os.path.join(tmp, name + ".o")
        cmd = [cc, "-c"] + cflags + include_flags(cc) + [src, "-o", obj]
        proc = run_cmd(cmd, timeout=600, capture_output=True, text=True,
                       what=cc + " compile of " + name)
        if proc.returncode != 0:
            return fail(cc + " failed:\n" + proc.stdout + proc.stderr)
    print("PASS %s: compiles for %s (link not attempted)" % (name, target))
    return 0


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def profile_case(goose):
    """The --freestanding profile's flags, and every build it refuses.

    Run with --dry-run so that code generation and the native-part decision
    happen while no C compiler or linker runs: what fails is the profile's
    rule, not a missing header or a native build. GOOSE_CC and the
    GOOSE_LIBC_* overrides are taken out of the environment of every case:
    what the profile answers must come from the target table and the build
    tree, never from the shell a developer happens to sit in.
    """
    with tempfile.TemporaryDirectory(prefix="gs-profile-") as tmp:
        env = dict(os.environ)
        env["GOOSE_HOME"] = os.path.join(tmp, "home")
        for var in ("GOOSE_CC", "GOOSE_LIBC_PATH", "GOOSE_LIBC_CRT0",
                    "GOOSE_LIBC_INCLUDE"):
            env.pop(var, None)

        # A deterministic aarch64-linux-gnu-gcc: the target's default_cc
        # has to resolve on machines that never installed the real
        # cross-compiler (the CI's freestanding job among them). The stub
        # answers the three probes the driver makes - the banner it is
        # classified by, the triple it is checked against, and the
        # internal include directory the compile names - and nothing else:
        # every case here runs --dry-run, so the stub is never asked to
        # build. It lives in the temp tree; its PATH entry goes in only
        # for the cases that ask for it, and the temp tree takes both away
        # when the case is done.
        stubdir = os.path.join(tmp, "stubbin")
        os.makedirs(stubdir)
        stub = os.path.join(stubdir, "aarch64-linux-gnu-gcc")
        with open(stub, "w") as f:
            f.write("#!/bin/sh\n"
                    "case \"$1\" in\n"
                    "  --version) echo 'aarch64-linux-gnu-gcc (stub) 15.2.0';"
                    " echo 'Copyright (C) 2025 Free Software Foundation, Inc.';;\n"
                    "  -dumpmachine) echo 'aarch64-linux-gnu';;\n"
                    "  -print-file-name=include) echo '/usr/include';;\n"
                    "  *) echo 'stub: unsupported call' >&2; exit 1;;\n"
                    "esac\n")
        os.chmod(stub, 0o755)

        def goose_run(args, at=None, exe=None):
            e = dict(env)
            if at:
                e.update(at)
            proc = run_cmd([exe or goose] + args, timeout=600, cwd=tmp, env=e,
                           capture_output=True, text=True,
                           what="goose %s" % args[0])
            return proc.returncode, proc.stdout + proc.stderr

        def with_stub(extra=None):
            """An env overlay: the stub's directory at the head of PATH."""
            at = {"PATH": os.pathsep.join(
                [stubdir, os.environ.get("PATH", "")])}
            if extra:
                at.update(extra)
            return at

        def write(name, text):
            path = os.path.join(tmp, name)
            with open(path, "w") as f:
                f.write(text)
            return path

        probe = write("probe.goose", "fn main() {}\n")
        code, out = goose_run(["build", "--freestanding", "--dry-run", probe])
        require(code == 0, out)
        for frag in ("-nostdlib", "-static", "-no-pie", "_start", "crt0.o",
                     "libgs_c.a", "-ffunction-sections", "-Wl,--gc-sections"):
            require(frag in out, "missing %s:\n%s" % (frag, out))

        for bad, message in (
                (["--shared"],
                 "the freestanding profile cannot build a shared library (--shared)"),
                (["--standalone"],
                 "the freestanding profile always links libgs_c (--standalone)"),
                (["--jit"],
                 "the freestanding profile cannot use the JIT (--jit)")):
            code, out = goose_run(["build", "--freestanding", *bad, probe])
            require(code == 1 and message in out, out)

        code, out = goose_run(["run", "--freestanding", probe])
        require(code == 1 and
                "the freestanding profile is an option of goose build" in out, out)

        # --target: the profile table says which targets the driver builds
        # for, which compiler each wants, which flags each compiles with
        # and where its artifacts live.
        code, out = goose_run(["build", "--freestanding", "--target",
                               "x86_64-linux", "--dry-run", probe])
        require(code == 0, out)
        require("/x86_64-linux/libgs_c.a" in out,
                "the dry-run link line does not name the target's directory:\n" + out)
        require("-x86_64-linux-fs" in out,
                "the runtime cache key does not carry the target name:\n" + out)
        # The x86-64 profile's program flags, and none of aarch64's.
        require("-fcf-protection=none" in out and "-mno-outline-atomics" not in out,
                "the x86_64-linux commands lack its program flags:\n" + out)
        print("x86_64-linux dry-run commands:")
        for line in out.splitlines():
            if "libgs_c.a" in line:
                print("  " + line)

        # A name the table does not carry: refused with the list of the
        # targets goose builds programs for.
        code, out = goose_run(["build", "--freestanding", "--target",
                               "riscv64-linux", "--dry-run", probe])
        require(code == 1 and
                "--target must be one of: x86_64-linux, aarch64-linux" in out, out)

        # --target without the profile it selects: refused. The rule runs
        # off a scan before the parse loop, so even commands that answer
        # early - `goose toolchain`, the loop's hidden modes - refuse too
        # instead of ignoring the flag.
        code, out = goose_run(["build", "--target", "aarch64-linux", probe])
        require(code == 1 and "--target is only for --freestanding" in out, out)
        code, out = goose_run(["toolchain", "--target", "aarch64-linux"])
        require(code == 1 and "--target is only for --freestanding" in out, out)

        # A compiler that says it builds for another machine: refused in
        # full text - "compiler <path> targets <triple>, not the aarch64
        # of target aarch64-linux" - the triple taken from the same cc
        # the case passes, before anything about the target's artifacts
        # is consulted.
        triple = run_cmd(["cc", "-dumpmachine"], timeout=60,
                         capture_output=True, text=True).stdout.strip()
        code, out = goose_run(["build", "--freestanding", "--target",
                               "aarch64-linux", "--cc", "cc", "--dry-run", probe])
        require(code == 1 and "aarch64" in out, out)
        require(re.search(r"compiler \S+ targets " + re.escape(triple) +
                          r", not the aarch64 of target aarch64-linux", out),
                "the refusal does not carry the full text against cc's "
                "own triple:\n" + out)

        # Without --cc the target's default_cc chooses the compiler, and
        # that choice is proven, not assumed: the stub answers for
        # aarch64-linux-gnu-gcc at the head of PATH on every machine, and
        # the compiler is checked before the artifacts, so an unresolved
        # or wrong default_cc would refuse with the compiler's own text
        # rather than this one. The case runs from an isolated copy of
        # the compiler (the pattern libc_discover_test.py sets up), so
        # the refusal stays the missing artifacts whether or not the port
        # tasks have since built the real archive into build/libgs_c.
        iso = os.path.join(tmp, "iso", "run", "goosebin")
        os.makedirs(iso, exist_ok=True)
        iso_goose = os.path.join(iso, "goose")
        shutil.copy2(goose, iso_goose)
        code, out = goose_run(["build", "--freestanding", "--target",
                               "aarch64-linux", "--dry-run", probe],
                              at=with_stub(), exe=iso_goose)
        require(code == 1 and
                "no libgs_c.a and crt0.o for target aarch64-linux" in out and
                "compiler" not in out, out)

        # And what the aarch64 profile compiles with once its artifacts
        # are there: synthetic ones under a GOOSE_LIBC_PATH root - an
        # ELF crt0.o and an archive whose first member carry e_machine
        # 0xb7 - plus the stub as the default compiler. The dry-run
        # names the target's directory, its runtime cache key, and its
        # own program flags; the x86-only -fcf-protection=none must not
        # appear.
        art = os.path.join(tmp, "artifacts")
        per = os.path.join(art, "aarch64-linux")
        os.makedirs(per)
        head = bytearray(64)
        head[0:4] = b"\x7fELF"
        head[18] = 0xB7          # e_machine little-endian: 0xb7, 0x00
        with open(os.path.join(per, "crt0.o"), "wb") as f:
            f.write(head)
        member = os.path.join(tmp, "member.o")
        with open(member, "wb") as f:
            f.write(head)
        proc = run_cmd(["ar", "qc", os.path.join(per, "libgs_c.a"), member],
                       timeout=60, capture_output=True, text=True)
        require(proc.returncode == 0, "ar qc failed:\n" + proc.stdout + proc.stderr)
        code, out = goose_run(["build", "--freestanding", "--target",
                               "aarch64-linux", "--dry-run", probe],
                              at=with_stub({"GOOSE_LIBC_PATH": art}))
        require(code == 0, out)
        require("/aarch64-linux/libgs_c.a" in out,
                "the dry-run link line does not name the target's directory:\n" + out)
        require("-aarch64-linux-fs" in out,
                "the runtime cache key does not carry the target name:\n" + out)
        require("-mno-outline-atomics" in out and "-fcf-protection=none" not in out,
                "the aarch64-linux commands lack its program flags:\n" + out)
        print("aarch64-linux dry-run commands:")
        for line in out.splitlines():
            if "libgs_c.a" in line:
                print("  " + line)

        # The bare-metal entry is the library's own target, not a target
        # goose builds programs for.
        code, out = goose_run(["build", "--freestanding", "--target",
                               "aarch64-none", "--dry-run", probe])
        require(code == 1 and "aarch64-none" in out and "bare" in out, out)

        # A package with a native part, reached by a call so that the
        # program needs it linked.
        shutil.copytree(os.path.join(HERE, "native_pkg"),
                        os.path.join(tmp, "native_pkg"))
        native = write("native_probe.goose",
                       'import std;\n'
                       'import native_pkg from "./native_pkg";\n'
                       'fn main() {\n'
                       '    print(native_pkg::twice(21));\n'
                       '}\n')
        code, out = goose_run(["build", "--freestanding", "--dry-run", native])
        require(code == 1 and
                "freestanding cannot link a native package" in out, out)
        # The refusal must come before the native part is configured or
        # built: a CMake command here means only the link-time guard ran.
        require("cmake" not in out, out)

        # A dynamic extern that the program calls, mapped by its sidecar.
        dyn = write("dyn_probe.goose",
                    'import std;\n'
                    'extern "dyn" { fn f() -> i32; }\n'
                    'fn main() {\n'
                    '    print(f());\n'
                    '}\n')
        write("dyn_probe.build", 'dylibs = ["dyn=libnosuch.so"];\n')
        code, out = goose_run(["build", "--freestanding", "--dry-run", dyn])
        require(code == 1 and
                "freestanding cannot use dynamic externs" in out, out)
        print("PASS --profile: freestanding flags found, every refusal reported")
    return 0


def docs_case(package_dir, target):
    spec_for(target)
    text = Path(os.path.join(ROOT, "docs", "command_line.md")).read_text()
    require("--freestanding" in text, "docs/command_line.md lacks --freestanding")
    require("libgs_c" in text, "docs/command_line.md lacks libgs_c")
    # The cross target is part of the profile users get: the option that
    # picks it and the emulator its acceptance runs under must be named
    # where the freestanding profile is described.
    require("--target" in text, "docs/command_line.md lacks --target")
    require("qemu-aarch64" in text, "docs/command_line.md lacks qemu-aarch64")
    if not package_dir:
        print("PASS --docs: documentation describes the freestanding profile")
        return 0
    package = Path(package_dir)
    require(package.is_absolute(),
            "--package must be absolute: docs_case runs the packaged "
            "goose with cwd=tempdir")
    for rel in ("libgs_c/" + target + "/libgs_c.a",
                "libgs_c/" + target + "/crt0.o", "libgs_c/include/stdio.h",
                "licenses/musl/COPYRIGHT", "licenses/musl/NOTICE"):
        require((package / rel).exists(), "release package lacks " + rel)
    with tempfile.TemporaryDirectory(prefix="gs-docs-") as tmp:
        probe = os.path.join(tmp, "probe.goose")
        with open(probe, "w") as f:
            f.write("fn main() {}\n")
        env = {k: v for k, v in os.environ.items()
               if not k.startswith("GOOSE_LIBC_")}
        proc = run_cmd([str(package / "goose"), "build", "--freestanding",
                        "--dry-run", probe], timeout=60, cwd=tmp, env=env,
                       capture_output=True, text=True,
                       what="packaged goose --freestanding")
        require(proc.returncode == 0,
                "packaged goose --freestanding failed:\n" +
                proc.stdout + proc.stderr)
        out = proc.stdout + proc.stderr
        require("libgs_c.a" in out, "packaged goose did not use libgs_c.a")
        require(str(package) in out, "libgs_c.a is not inside the package")
    print("PASS --docs: package ships and finds the freestanding artifacts")
    return 0


def goose_apps_case(goose, name, target):
    """Build goose applications with --freestanding and run them."""
    program_target(target)
    if name:
        names = [name]
    else:
        names = sorted(f[:-6] for f in os.listdir(HERE)
                       if f.startswith("t_app_") and f.endswith(".goose"))
    if not names:
        raise RuntimeError("no t_app_*.goose applications")
    with tempfile.TemporaryDirectory(prefix="gs-app-") as tmp:
        env = dict(os.environ)
        env["GOOSE_HOME"] = os.path.join(tmp, "home")
        for stem in names:
            src = os.path.join(HERE, stem + ".goose")
            if not os.path.exists(src):
                raise RuntimeError("no such application: " + src)
            exe = os.path.join(tmp, stem)
            proc = run_cmd([goose, "build", "--freestanding",
                            "--target", target, "-o", exe, src],
                           timeout=600, cwd=tmp, env=env,
                           capture_output=True, text=True,
                           what="goose build " + stem)
            if proc.returncode != 0:
                raise RuntimeError("goose build %s failed:\n" % stem +
                                   proc.stdout + proc.stderr)
            error = elf_check(exe, target)
            if error:
                raise RuntimeError(error)
            proc = run_cmd(qemu_prefix(target) + [exe], timeout=60, cwd=tmp,
                           env=env, capture_output=True, text=True,
                           what=stem + " run")
            if proc.returncode != 0:
                raise RuntimeError("%s exited %d: stdout=%r stderr=%r"
                                   % (stem, proc.returncode, proc.stdout,
                                      proc.stderr))
            expected = GOOSE_EXPECTED.get(stem)
            if expected is not None and proc.stdout != expected:
                raise RuntimeError("%s stdout %r != %r"
                                   % (stem, proc.stdout, expected))
            print("PASS %s: %s" % (stem, proc.stdout.strip()))
    return 0


def compile_runtime_case(goose, target):
    """Compile goose's emitted runtime against our headers, at -O2 and -O0,
    and run the division probe on the target's own instructions."""
    program_target(target)
    # Any outlined-atomic helper (__aarch64_ldadd4_acq_rel and
    # __aarch64_ldadd8_acq_rel, measured at both levels) appears as soon as
    # -mno-outline-atomics is dropped from the target's profile, so the
    # prefix guards that flag instead of a bug already fixed. __multi3 is
    # absent today at both levels (the emitted runtime's 128-bit products
    # lower to mul/umulh), and it stays in the list as a deliberate guard:
    # a future 128-bit multiply must not start calling libgcc's routine
    # without this gate noticing.
    bad = ("__libc_start_main", "__tls_get_addr", "__uflow",
           "__stack_chk_fail", "__udivti3", "__umodti3", "__multi3",
           "__aarch64_")
    with tempfile.TemporaryDirectory(prefix="gs-runtime-") as tmp:
        src = os.path.join(tmp, "runtime.c")
        proc = run_cmd([goose, "--emit-runtime", src], timeout=600,
                       capture_output=True, text=True,
                       what="goose --emit-runtime")
        if proc.returncode != 0:
            raise RuntimeError("goose --emit-runtime failed:\n" +
                               proc.stdout + proc.stderr)
        lib = os.path.join(targets.libc_dir(target), "libgs_c.a")
        proc = run_cmd(["nm", "-g", "--defined-only", lib], timeout=60,
                       capture_output=True, text=True)
        for helper in ("__popcountdi2", "__popcountsi2"):
            if proc.returncode != 0 or helper not in proc.stdout:
                raise RuntimeError("libgs_c.a does not provide " + helper)
        cc = cc_for(target)
        cflags, ldflags = flags_for(target)
        for opt in ("-O2", "-O0"):
            obj = os.path.join(tmp, "runtime%s.o" % opt.replace("-", ""))
            cmd = ([cc] + cflags + [opt] + include_flags(cc) +
                   ["-c", src, "-o", obj])
            proc = run_cmd(cmd, timeout=600, capture_output=True, text=True,
                           what=cc + " runtime " + opt)
            if proc.returncode != 0:
                raise RuntimeError("%s %s failed:\n" % (cc, opt) +
                                   proc.stdout + proc.stderr)
            proc = run_cmd(["nm", "-u", obj], timeout=60,
                           capture_output=True, text=True)
            if proc.returncode != 0:
                raise RuntimeError("nm -u failed: " + proc.stderr.strip())
            for name in bad:
                if name in proc.stdout:
                    raise RuntimeError("%s is referenced at %s" % (name, opt))
        # rt_divu.c checks the 128/64 division behind GS_DIVU on the
        # target's own instructions: the composite path against x / d and
        # the direct call against q * d + rem == hi:0...0, with 64-bit
        # arithmetic only. Build and run it at the runtime's two levels.
        spec = spec_for(target)
        lib_dir = targets.libc_dir(target)
        # program_target() above keeps a bare target out of this path, so
        # the crt0 object has its usual name; write it explicitly rather
        # than taking a linker-script flag as a path.
        crt0 = os.path.join(lib_dir, "crt0.o")
        archive = os.path.join(lib_dir, "libgs_c.a")
        probe = os.path.join(HERE, "rt_divu.c")
        for opt in ("-O2", "-O0"):
            exe = os.path.join(tmp, "rt_divu" + opt.replace("-", ""))
            cmd = ([cc] + cflags + [opt] + include_flags(cc) + ldflags +
                   [probe, crt0, archive, "-o", exe])
            proc = run_cmd(cmd, timeout=600, capture_output=True, text=True,
                           what=cc + " rt_divu " + opt)
            if proc.returncode != 0:
                raise RuntimeError("rt_divu %s failed to build:\n" % opt +
                                   proc.stdout + proc.stderr)
            proc = run_cmd(qemu_prefix(target) + [exe], timeout=300,
                           capture_output=True, text=True,
                           what="rt_divu " + opt)
            if proc.returncode != 0:
                raise RuntimeError("rt_divu %s exited %d: stdout=%r stderr=%r"
                                   % (opt, proc.returncode, proc.stdout,
                                      proc.stderr))
        print("PASS --compile-runtime: runtime compiles freestanding at -O2 and -O0")
    return 0


def math_accuracy_case(out_dir, target):
    """Build the three math accuracy variants and write their outputs.

    The freestanding variant uses the target's flags, artifacts and
    compiler without the system libc, and runs under the target's qemu;
    the two hosted variants are host reference builds with the system
    headers and libm. Each binary writes "<function> <case> <bits>"
    lines, captured into a matching .txt file for mathcheck.py.
    """
    program_target(target)
    src = os.path.join(HERE, "t_mathaccel.c")
    if not os.path.exists(src):
        raise RuntimeError("no such fixture: " + src)
    lib_dir = targets.libc_dir(target)
    for artifact in ("libgs_c.a", spec_for(target)["crt0"]):
        if not os.path.exists(os.path.join(lib_dir, artifact)):
            raise RuntimeError("missing " + os.path.join(lib_dir, artifact) +
                               "; build the library first (cmake -B build)")
    out = os.path.abspath(out_dir)
    os.makedirs(out, exist_ok=True)
    cc = cc_for(target)
    cflags, ldflags = flags_for(target)
    variants = [
        ("freestanding", [cc] + cflags + ["-DGS_MATH_FREESTANDING"] +
         include_flags(cc) + ldflags +
         [src, os.path.join(lib_dir, spec_for(target)["crt0"]),
          os.path.join(lib_dir, "libgs_c.a"), "-o",
          os.path.join(out, "freestanding")]),
        ("hosted", [HOST_CC, "-O2", "-DGS_MATH_GLIBC", src, "-lm",
                    "-o", os.path.join(out, "hosted")]),
        ("longdouble", [HOST_CC, "-O2", "-DGS_MATH_LONGDOUBLE", src, "-lm",
                        "-o", os.path.join(out, "longdouble")]),
    ]
    for stem, cmd in variants:
        proc = run_cmd(cmd, timeout=600, capture_output=True, text=True,
                       what=stem + " build")
        if proc.returncode != 0:
            raise RuntimeError("%s build failed:\n%s%s"
                               % (stem, proc.stdout, proc.stderr))
        exe = os.path.join(out, stem)
        # out/freestanding belongs to the target and is machine-checked
        # against it; the two hosted variants are host reference builds.
        if stem == "freestanding" and not elf_machine_ok(exe, target):
            raise RuntimeError("%s: ELF e_machine is not %s, the machine "
                               "of target %s"
                               % (stem, spec_for(target)["elf_machine"],
                                  target))
        prefix = qemu_prefix(target) if stem == "freestanding" else []
        proc = run_cmd(prefix + [exe], timeout=120, cwd=out,
                       capture_output=True, text=True, what=stem + " run")
        if proc.returncode != 0:
            raise RuntimeError("%s exited %d: stdout=%r stderr=%r"
                               % (stem, proc.returncode, proc.stdout,
                                  proc.stderr))
        with open(os.path.join(out, stem + ".txt"), "w") as f:
            f.write(proc.stdout)
        print("PASS math-accuracy %s: %d cases"
              % (stem, len(proc.stdout.splitlines())))
    return 0


def main(argv):
    parser = argparse.ArgumentParser(
        description="Build and run a freestanding libgs_c fixture, or check "
                    "the compiler's --freestanding profile.")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--fixture", metavar="NAME",
                       help="fixture to build and run, e.g. t_hello")
    group.add_argument("--profile", action="store_true",
                       help="check the --freestanding profile through --dry-run")
    group.add_argument("--compile-runtime", action="store_true",
                       help="compile the emitted runtime against libgs_c headers")
    group.add_argument("--docs", action="store_true",
                       help="check the freestanding documentation and package")
    group.add_argument("--math-accuracy", action="store_true",
                       help="build and run the math accuracy variants")
    parser.add_argument("--goose-apps", action="store_true",
                        help="build and run the t_app_*.goose applications")
    parser.add_argument("--target", metavar="NAME",
                        default=targets.default_target(),
                        help="build target from the generated table "
                             "(default: the table's default target)")
    parser.add_argument("--package", metavar="DIR",
                        help="the release package directory for --docs")
    parser.add_argument("--out", metavar="DIR",
                        help="output directory for --math-accuracy")
    parser.add_argument("--check-elf", action="store_true",
                        help="require a static non-PIE ELF of the target, "
                             "without libc")
    parser.add_argument("--exe", metavar="OUT",
                        help="with --fixture: build the binary to this exact "
                             "path and keep it (for check.py's chroot run)")
    parser.add_argument("--compile-only", action="store_true",
                        help="with --fixture: compile the fixture to an "
                             "object and stop before the link - for a "
                             "target whose libc side does not carry the "
                             "fixture's symbols yet")
    args = parser.parse_args(argv)
    if not (args.fixture or args.profile or args.compile_runtime or
            args.docs or args.math_accuracy or args.goose_apps):
        parser.error("one of --fixture, --profile, --compile-runtime, "
                     "--docs, --math-accuracy, --goose-apps is required")
    if args.math_accuracy and not args.out:
        parser.error("--math-accuracy requires --out")
    if args.out and not args.math_accuracy:
        parser.error("--out is only used with --math-accuracy")
    if args.exe and not args.fixture:
        parser.error("--exe is only used with --fixture")
    if args.compile_only and not args.fixture:
        parser.error("--compile-only is only used with --fixture")
    try:
        spec_for(args.target)
    except RuntimeError as e:
        return fail(str(e))
    if args.docs:
        try:
            return docs_case(args.package, args.target)
        except RuntimeError as e:
            return fail(str(e))
    if args.math_accuracy:
        try:
            return math_accuracy_case(args.out, args.target)
        except RuntimeError as e:
            return fail(str(e))
    if args.profile or args.compile_runtime or args.goose_apps:
        goose = os.path.join(BUILD, "goose")
        if not os.path.isfile(goose):
            return fail("missing build/goose; build the compiler first "
                        "(cmake -B build)")
        try:
            if args.profile:
                return profile_case(goose)
            if args.compile_runtime:
                return compile_runtime_case(goose, args.target)
            return goose_apps_case(goose, args.fixture, args.target)
        except RuntimeError as e:
            return fail(str(e))
    if args.compile_only:
        return compile_only(args.fixture, args.target)
    try:
        return run_fixture(args.fixture, args.check_elf, args.exe,
                           args.target)
    except RuntimeError as e:
        return fail(str(e))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
