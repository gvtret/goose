#!/usr/bin/env python3
"""Check the single source of the build targets and its three views.

Reads src/targets.json and verifies it against the plan's Global
Constraints: schema 1, exactly the six targets x86_64-linux,
aarch64-linux, aarch64-none, riscv32-none, esp32-none and
x86_64-windows,
-fcf-protection=none only on x86, -mno-outline-atomics only on aarch64,
the RV32 flags on the riscv32 bare target, the call0 literal-pool flags
on the Xtensa bare target, qemu empty on x86 and the bare targets and
qemu-aarch64 on aarch64-linux and wine on x86_64-windows, the
elf_machine values (the pe sentinel on the windows target), the
import_dlls surface of the windows target (harness-only: no TargetSpec
field), the lib_sources lists (the bare targets' core subsets) and the
default target. The
default GS_EXTRA_TARGETS must name the three non-host targets of the
default build and must not name riscv32-none, which stays a target
table entry built only when asked for. It
checks pending_sources against the tree in both directions (a pending
path must be missing, a lib_sources path must be present or pending),
compiles the generated src/targets.h at -std=c++20 -Wall -Wextra -Werror
(a missing C++ compiler fails, never a skip), checks that
src/libgs_c/CMakeLists.txt builds libgs_c from the generated
GS_TARGET_${GS_HOST_STEM}_LIB_SOURCES (while a literal source block is
still in the file it is matched against lib_sources), and runs
`scripts/gen_targets.py --check`, so a generated file that drifted from
the JSON fails, and imports the generated
test/freestanding/targets.py, checking TARGETS, TARGET_SCHEMA and
default_target() against the same data. --check-git compares the three
generated working files against HEAD: a difference or a file not
committed is a FAIL.
"""

import difflib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SPEC = os.path.join(ROOT, "src", "targets.json")
GENERATOR = os.path.join(ROOT, "scripts", "gen_targets.py")
# The generated files, relative to the repository root.
GENERATED = [
    os.path.join("src", "targets.h"),
    os.path.join("cmake", "targets.cmake"),
    os.path.join("test", "freestanding", "targets.py"),
]

SCHEMA = "1"
NAMES = ["x86_64-linux", "aarch64-linux", "aarch64-none",
         "riscv32-none", "esp32-none", "x86_64-windows"]
QEMU = {"x86_64-linux": "", "aarch64-linux": "qemu-aarch64",
        "aarch64-none": "", "riscv32-none": "qemu-system-riscv32",
        "esp32-none": "", "x86_64-windows": "wine"}
ELF_MACHINE = {"x86_64-linux": "0x3e", "aarch64-linux": "0xb7",
               "aarch64-none": "0xb7", "riscv32-none": "0xf3",
               "esp32-none": "0x5e", "x86_64-windows": "pe"}
# The windows target's direct-DLL import surface and the environment
# variable that locates the DLLs (design S8 4.15). The fields are
# harness-only: TargetSpec carries none of them until the driver stage
# links PE images (S9).
WINDOWS_IMPORT_DLLS = ["kernel32.dll", "ws2_32.dll"]
WINDOWS_DLL_DIR_ENV = "GS_WIN_DLL_DIR"
X86_ONLY = "-fcf-protection=none"
AARCH64_ONLY = "-mno-outline-atomics"
# The RV32 ISA/ABI pair the riscv32 bare target compiles with; the
# ESP-IDF compiler rejects -mno-outline-atomics, which stays
# aarch64-only.
RV32_ONLY = ("-march=rv32imc", "-mabi=ilp32")
# The call0 ABI plus the literal-pool flags: without
# -mtext-section-literals the assembler scatters l32r literals behind
# their uses, and without -mlongcalls a call to an address more than
# 256 KiB away does not encode. -mabi=call0 keeps the register-window
# option out of the objects: a bare entry point manages no window state.
XTENSA_ONLY = ("-mabi=call0", "-mlongcalls", "-mtext-section-literals")
# The bare targets' core subsets, as the plan fixes them. The aarch64
# one takes math/core.c (fsqrt); the RV32IMC and Xtensa LX6 ones take
# math/sqrt_soft.c instead, because math/core.c's float functions pull
# libgcc soft-float helpers on a machine without a hardware sqrt.
BARE_SOURCES = ["core/strings.c", "core/builtins.c", "core/qsort.c",
                "math/core.c", "core/errno_bare.c"]
RV32_SOURCES = ["core/strings.c", "core/builtins.c", "core/qsort.c",
                "math/sqrt_soft.c", "core/errno_bare.c"]
ESP32_SOURCES = ["core/strings.c", "core/builtins.c", "core/qsort.c",
                 "math/sqrt_soft.c", "core/errno_bare.c"]
# The default build's non-host targets (src/libgs_c/CMakeLists.txt):
# riscv32-none is frozen out of it and builds only when named.
DEFAULT_EXTRA_TARGETS = ["aarch64-linux", "aarch64-none", "esp32-none"]
# The library's literal source block, while src/libgs_c/CMakeLists.txt
# still lists it; the task 4 rewrite moved the block to the generated
# variable, and the check then turns to that variable's use.
ADD_LIBRARY = "add_library(libgs_c STATIC"
# The spelling the moved block must carry instead of a literal list: the
# generated per-target variable, expanded through the host stem.
ADD_LIBRARY_VAR = re.compile(
    r"add_library\(libgs_c STATIC \$\{GS_TARGET_\$\{GS_HOST_STEM\}"
    r"_LIB_SOURCES\}\)")
# A translation unit compiled against the generated header, so a defect
# in render_h (a swapped initializer, a wrong field type, a missing
# include) fails this test instead of the build in task 3.
PROBE_TU = '''#include "targets.h"

int main() {
    const TargetSpec* t = FindTargetSpec("x86_64-linux");
    if (t == nullptr) {
        return 1;
    }
    for (const char* const* f = t->cflags; *f != nullptr; ++f) {
        (void)f;
    }
    return t->elf_machine == 0 ? 1 : 0;
}
'''


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def run(cmd):
    proc = subprocess.run(cmd, timeout=120, capture_output=True, text=True,
                          cwd=ROOT)
    return proc


def check_json(spec):
    """The source of truth alone, against the Global Constraints."""
    require(str(spec.get("schema_version")) == SCHEMA,
            "schema_version %r, expected %r" % (spec.get("schema_version"), SCHEMA))
    targets = spec.get("targets")
    require(isinstance(targets, list), "targets is not a list")
    require([t.get("name") for t in targets] == NAMES,
            "target names %r, expected %r" % ([t.get("name") for t in targets], NAMES))
    by_name = {t["name"]: t for t in targets}
    require(X86_ONLY in by_name["x86_64-linux"]["cflags"]
            and AARCH64_ONLY not in by_name["x86_64-linux"]["cflags"],
            "x86_64-linux cflags %r" % (by_name["x86_64-linux"]["cflags"],))
    for name in ("aarch64-linux", "aarch64-none"):
        require(AARCH64_ONLY in by_name[name]["cflags"]
                and X86_ONLY not in by_name[name]["cflags"],
                "%s cflags %r" % (name, by_name[name]["cflags"]))
    # riscv32-none: the RV32 ISA and ABI in both flag sets, and neither
    # of the other architectures' private flags - the ESP-IDF compiler
    # rejects -mno-outline-atomics outright and -fcf-protection is x86's.
    rv32 = by_name["riscv32-none"]
    for field in ("cflags", "program_cflags"):
        for flag in RV32_ONLY:
            require(flag in rv32[field],
                    "riscv32-none %s lacks %s: %r"
                    % (field, flag, rv32[field]))
        for flag in (AARCH64_ONLY, X86_ONLY):
            require(flag not in rv32[field],
                    "riscv32-none %s carries %s: %r"
                    % (field, flag, rv32[field]))
    require(rv32["arch"] == "riscv32" and rv32["os"] == "none",
            "riscv32-none arch/os %r/%r, expected riscv32/none"
            % (rv32["arch"], rv32["os"]))
    require(rv32["default_cc"] == "riscv32-esp-elf-gcc",
            "riscv32-none default_cc %r, expected 'riscv32-esp-elf-gcc'"
            % (rv32["default_cc"],))
    require(rv32["machine"] == "RISC-V",
            "riscv32-none machine %r, expected 'RISC-V'" % (rv32["machine"],))
    # The bare link names the script beside crt0.o, and the entry source
    # is the riscv32 one: a copy-pasted aarch64 path would break Task 3.
    require(rv32["crt0"] == "-Wl,-T,link.ld",
            "riscv32-none crt0 %r, expected '-Wl,-T,link.ld'" % (rv32["crt0"],))
    require(rv32["crt0_src"] == "arch/riscv32/crt0.S",
            "riscv32-none crt0_src %r, expected 'arch/riscv32/crt0.S'"
            % (rv32["crt0_src"],))
    require(not rv32["pending_sources"],
            "riscv32-none pending_sources %r, expected empty"
            % (rv32["pending_sources"],))
    # esp32-none: the call0 Xtensa bare target. Its flag sets carry the
    # literal-pool trio and none of the other architectures' private
    # flags (the ESP-IDF compiler rejects -mno-outline-atomics, RV32
    # rejects -mabi=call0, and -fcf-protection is x86's).
    esp = by_name["esp32-none"]
    require(esp["arch"] == "xtensa" and esp["os"] == "none",
            "esp32-none arch/os %r/%r, expected xtensa/none"
            % (esp["arch"], esp["os"]))
    require(esp["default_cc"] == "xtensa-esp32-elf-gcc",
            "esp32-none default_cc %r, expected 'xtensa-esp32-elf-gcc'"
            % (esp["default_cc"],))
    require(esp["machine"] == "Xtensa",
            "esp32-none machine %r, expected 'Xtensa'" % (esp["machine"],))
    for field in ("cflags", "program_cflags"):
        for flag in XTENSA_ONLY:
            require(flag in esp[field],
                    "esp32-none %s lacks %s: %r"
                    % (field, flag, esp[field]))
        for flag in (AARCH64_ONLY, X86_ONLY) + RV32_ONLY:
            require(flag not in esp[field],
                    "esp32-none %s carries %s: %r"
                    % (field, flag, esp[field]))
    # The bare entry pairs crt0.o with the linker script beside it; the
    # script itself puts the .literal pool before .text.
    require(esp["crt0"] == "-Wl,-T,link.ld",
            "esp32-none crt0 %r, expected '-Wl,-T,link.ld'" % (esp["crt0"],))
    require(esp["crt0_src"] == "arch/xtensa/crt0.S",
            "esp32-none crt0_src %r, expected 'arch/xtensa/crt0.S'"
            % (esp["crt0_src"],))
    require(esp["lib_sources"] == ESP32_SOURCES,
            "esp32-none lib_sources %r, expected %r"
            % (esp["lib_sources"], ESP32_SOURCES))
    require("math/core.c" not in esp["lib_sources"],
            "esp32-none lib_sources carries math/core.c")
    require(not esp["pending_sources"],
            "esp32-none pending_sources %r, expected empty"
            % (esp["pending_sources"],))
    for name, want in QEMU.items():
        require(by_name[name]["qemu"] == want,
                "%s qemu %r, expected %r" % (name, by_name[name]["qemu"], want))
    for name, want in ELF_MACHINE.items():
        require(by_name[name]["elf_machine"] == want,
                "%s elf_machine %r, expected %r"
                % (name, by_name[name]["elf_machine"], want))
    require(spec.get("default_target") == "x86_64-linux",
            "default_target %r, expected 'x86_64-linux'" % (spec.get("default_target"),))
    require(by_name["x86_64-linux"]["lib_sources"],
            "x86_64-linux lib_sources is empty")
    require(by_name["aarch64-linux"]["lib_sources"],
            "aarch64-linux lib_sources is empty")
    require(by_name["aarch64-none"]["lib_sources"] == BARE_SOURCES,
            "aarch64-none lib_sources %r, expected %r"
            % (by_name["aarch64-none"]["lib_sources"], BARE_SOURCES))
    require(by_name["riscv32-none"]["lib_sources"] == RV32_SOURCES,
            "riscv32-none lib_sources %r, expected %r"
            % (by_name["riscv32-none"]["lib_sources"], RV32_SOURCES))
    # The software sqrt stands in for math/core.c on RV32: the hardware
    # instruction module must stay out, or the archive needs an FPU.
    require("math/core.c" not in by_name["riscv32-none"]["lib_sources"],
            "riscv32-none lib_sources carries math/core.c")
    for name in ("aarch64-linux", "aarch64-none", "riscv32-none",
                 "esp32-none"):
        require(not any(s.startswith("arch/x86_64/")
                        for s in by_name[name]["lib_sources"]),
                "%s lib_sources carries an x86_64 arch file" % (name,))
    require(by_name["aarch64-none"]["crt0"] == "-Wl,-T,link.ld",
            "aarch64-none crt0 %r, expected '-Wl,-T,link.ld'"
            % (by_name["aarch64-none"]["crt0"],))
    # x86_64-windows: the PE target of S8. The runner doubles as the
    # launch prefix (qemu_prefix() returns ["wine"]), the crt0 field
    # records the entry flag (the object keeps its plain name), and the
    # import surface is exactly the two allowed DLLs.
    win = by_name["x86_64-windows"]
    require(win["arch"] == "x86_64" and win["os"] == "windows",
            "x86_64-windows arch/os %r/%r, expected x86_64/windows"
            % (win["arch"], win["os"]))
    require(win["default_cc"] == "x86_64-w64-mingw32-gcc",
            "x86_64-windows default_cc %r, expected "
            "'x86_64-w64-mingw32-gcc'" % (win["default_cc"],))
    require(win["machine"] == "PE32+",
            "x86_64-windows machine %r, expected 'PE32+'" % (win["machine"],))
    require(win["crt0"] == "-Wl,-e,_start",
            "x86_64-windows crt0 %r, expected '-Wl,-e,_start'"
            % (win["crt0"],))
    require(win["crt0_src"] == "arch/x86_64_windows/crt0.S",
            "x86_64-windows crt0_src %r, expected "
            "'arch/x86_64_windows/crt0.S'" % (win["crt0_src"],))
    require(win["import_dlls"] == WINDOWS_IMPORT_DLLS,
            "x86_64-windows import_dlls %r, expected %r"
            % (win["import_dlls"], WINDOWS_IMPORT_DLLS))
    require(win["import_dlls_dir_env"] == WINDOWS_DLL_DIR_ENV,
            "x86_64-windows import_dlls_dir_env %r, expected %r"
            % (win["import_dlls_dir_env"], WINDOWS_DLL_DIR_ENV))
    require("-DGS_TARGET_WINDOWS" in win["cflags"]
            and "-DGS_TARGET_WINDOWS" in win["program_cflags"],
            "x86_64-windows flags lack the GS_TARGET_WINDOWS marker")
    for flag in ("-Wl,-e,_start", "-Wl,--subsystem,console",
                 "-Wl,--stack,0x2000000"):
        require(flag in win["program_link_flags"],
                "x86_64-windows program_link_flags lack %s" % flag)
    require("-ftls-model=local-exec" not in win["cflags"],
            "x86_64-windows cflags carry the local-exec TLS model, which "
            "emutls ignores (measured no-op, Task 2)")
    for name, target in by_name.items():
        if name == "x86_64-windows":
            continue
        require(not target["import_dlls"]
                and not target["import_dlls_dir_env"],
                "%s carries a windows-only import field" % name)
    print("PASS targets.json: schema 1, six targets, per-target flags, "
          "qemu, elf_machine, import_dlls, lib_sources, default")
    return by_name


def check_pending(by_name):
    """pending_sources is a promise of absence, read from the tree
    independently of the generator: every pending path must be missing,
    every lib_sources path must be present or pending. The generator
    enforces the same rule; this check is the tests own look."""
    root = os.path.join(ROOT, "src", "libgs_c")
    for name, target in by_name.items():
        pending = set(target["pending_sources"])
        require(pending <= set(target["lib_sources"]),
                "%s: pending_sources paths outside lib_sources" % name)
        for path in target["lib_sources"]:
            present = os.path.isfile(os.path.join(root, path))
            if present:
                require(path not in pending,
                        "%s: pending_sources lists %s, but the creating task "
                        "has already added it" % (name, path))
            else:
                require(path in pending,
                        "%s: lib_sources lists %s, which is neither in the "
                        "tree nor in pending_sources" % (name, path))
    print("PASS pending_sources: the declared absence matches the tree")


def check_frozen_riscv():
    """riscv32-none is frozen, not removed: it stays a target table
    entry and keeps its CMake branch, but the default GS_EXTRA_TARGETS
    must not name it (a plain configure would otherwise build it again).
    Read as plain text so the check needs no configure."""
    path = os.path.join(ROOT, "src", "libgs_c", "CMakeLists.txt")
    text = open(path, encoding="utf-8").read()
    match = re.search(r'set\(GS_EXTRA_TARGETS "([^"]*)" CACHE STRING', text)
    require(match is not None,
            "src/libgs_c/CMakeLists.txt has no set(GS_EXTRA_TARGETS ... "
            "CACHE STRING) default")
    names = match.group(1).split(";")
    require(names == DEFAULT_EXTRA_TARGETS,
            "default GS_EXTRA_TARGETS %r, expected %r"
            % (names, DEFAULT_EXTRA_TARGETS))
    require("riscv32-none" not in names,
            "the default GS_EXTRA_TARGETS still names the frozen "
            "riscv32-none")
    # The exact-old-default migration must stay conditional: an
    # unconditional removal would also delete an explicit
    # -DGS_EXTRA_TARGETS=riscv32-none and silently break the explicit
    # build the freeze promises to keep. This static check only proves
    # the guard is present; a functional configure is exercised by the
    # explicit riscv32 build in the task report.
    require(re.search(
        r'if\(GS_EXTRA_TARGETS STREQUAL "[^"]*"\)\s*'
        r'list\(REMOVE_ITEM GS_EXTRA_TARGETS "riscv32-none"\)', text),
        "the riscv32-none cache migration is not guarded by an old-default "
        "comparison: an explicit -DGS_EXTRA_TARGETS=riscv32-none would be "
        "removed too")
    print("PASS frozen riscv32-none: still in the table, not in the "
          "default GS_EXTRA_TARGETS; migration is conditional")


def check_generator():
    """The committed generated files still match what the JSON holds."""
    proc = run([sys.executable, GENERATOR, "--check"])
    require(proc.returncode == 0,
            "gen_targets.py --check failed:\n" + proc.stdout + proc.stderr)
    print("PASS gen_targets.py --check: the generated files match the JSON")


def cmake_list_sources():
    """The source list src/libgs_c/CMakeLists.txt passes to add_library,
    read as plain text; None when that block no longer lists files."""
    path = os.path.join(ROOT, "src", "libgs_c", "CMakeLists.txt")
    text = open(path, encoding="utf-8").read()
    start = text.find(ADD_LIBRARY)
    if start < 0:
        return None
    end = text.find(")", start)
    if end < 0:
        return None
    body = text[start + len(ADD_LIBRARY):end]
    lines = [line.strip() for line in body.splitlines() if line.strip()]
    if not lines or lines[0].startswith("${"):
        # The literal list is gone (task 4 moved the block to
        # GS_TARGET_${GS_HOST_STEM}_LIB_SOURCES): there is nothing to match.
        return None
    return lines


def check_cmake_list(by_name):
    """The library build must not drift apart from the x86_64-linux
    profile: while the block lists sources literally they must equal
    lib_sources, and once they are gone the block must build from the
    generated variable, so the profile stays the single source."""
    path = os.path.join(ROOT, "src", "libgs_c", "CMakeLists.txt")
    sources = cmake_list_sources()
    if sources is None:
        text = open(path, encoding="utf-8").read()
        require(ADD_LIBRARY_VAR.search(text),
                "src/libgs_c/CMakeLists.txt has no literal source list and "
                "does not build libgs_c from the generated "
                "GS_TARGET_${GS_HOST_STEM}_LIB_SOURCES")
        print("PASS lib_sources: the add_library block names the generated "
              "target variable")
        return
    want = by_name["x86_64-linux"]["lib_sources"]
    if sources != want:
        only_cmake = sorted(set(sources) - set(want))
        only_json = sorted(set(want) - set(sources))
        if not only_cmake and not only_json:
            raise RuntimeError("x86_64-linux lib_sources and the "
                               "add_library block list the same files in "
                               "a different order")
        raise RuntimeError(
            "x86_64-linux lib_sources drifted from the add_library block:\n"
            "  only in CMakeLists: " + ", ".join(only_cmake) + "\n"
            "  only in targets.json: " + ", ".join(only_json))
    print("PASS lib_sources: the x86 list matches src/libgs_c/CMakeLists.txt")


def check_header_compile():
    """Compile the generated header the way the driver does. Harness
    policy: a missing compiler is a FAIL, never a skip."""
    cxx = os.environ.get("CXX", "g++")
    if not shutil.which(cxx):
        raise RuntimeError("no C++ compiler " + cxx + " in PATH")
    with tempfile.TemporaryDirectory(prefix="gs-targets-h-") as tmp:
        src = os.path.join(tmp, "probe.cpp")
        with open(src, "w", encoding="utf-8") as f:
            f.write(PROBE_TU)
        proc = run([cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror",
                    "-fsyntax-only", "-I", os.path.join(ROOT, "src"), src])
        require(proc.returncode == 0,
                cxx + " rejected the generated src/targets.h:\n"
                + proc.stdout + proc.stderr)
    print("PASS targets.h: compiles with " + cxx
          + " -std=c++20 -Wall -Wextra -Werror")


def check_python_view(by_name):
    """The generated module agrees with the JSON, field for field."""
    try:
        import targets
    except ImportError as e:
        raise RuntimeError("cannot import the generated targets.py: " + str(e))
    require(targets.TARGET_SCHEMA == SCHEMA,
            "TARGET_SCHEMA %r, expected %r" % (targets.TARGET_SCHEMA, SCHEMA))
    require(list(targets.TARGETS) == NAMES,
            "TARGETS keys %r, expected %r" % (list(targets.TARGETS), NAMES))
    for name, spec_target in by_name.items():
        require(targets.TARGETS[name] == spec_target,
                "TARGETS[%r] differs from targets.json" % (name,))
    require(targets.default_target() == "x86_64-linux",
            "default_target() %r, expected 'x86_64-linux'"
            % (targets.default_target(),))
    print("PASS targets.py: TARGET_SCHEMA, TARGETS, default_target()")


def check_git():
    """The working generated files are the ones committed at HEAD."""
    for rel in GENERATED:
        proc = subprocess.run(["git", "show", "HEAD:" + rel],
                              cwd=ROOT, capture_output=True)
        require(proc.returncode == 0, "%s is not committed at HEAD" % (rel,))
        with open(os.path.join(ROOT, rel), "rb") as f:
            work = f.read()
        if proc.stdout != work:
            diff = difflib.unified_diff(
                proc.stdout.decode().splitlines(keepends=True),
                work.decode().splitlines(keepends=True),
                fromfile="HEAD:" + rel, tofile=rel)
            raise RuntimeError("%s differs from HEAD:\n" % (rel,)
                               + "".join(diff))
        print("PASS " + rel + ": matches HEAD")


def main(argv):
    try:
        if "--check-git" in argv:
            check_git()
            print("PASS targets generated files match the commit")
            return 0
        if not os.path.isfile(SPEC):
            return fail("missing " + os.path.relpath(SPEC, ROOT))
        if not os.path.isfile(GENERATOR):
            return fail("missing " + os.path.relpath(GENERATOR, ROOT))
        with open(SPEC) as f:
            spec = json.load(f)
        by_name = check_json(spec)
        check_pending(by_name)
        check_frozen_riscv()
        check_python_view(by_name)
        # Before the byte-level --check: a corrupted header must be caught
        # by the compiler, not only by the diff.
        check_header_compile()
        check_cmake_list(by_name)
        check_generator()
        print("PASS targets data source and its three views")
        return 0
    except RuntimeError as e:
        return fail(str(e))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
