#!/usr/bin/env python3
"""Generate the three views of the build targets from src/targets.json.

The JSON is the single source of the target profiles (schema_version 1).
This script turns it into:

  src/targets.h                  the C++ table: TargetSpec, kTargets,
                                 kTargetCount, FindTargetSpec
  cmake/targets.cmake            the CMake variables: GS_TARGET_NAMES,
                                 GS_HOST_TARGET, GS_TARGET_<NAME>_*
  test/freestanding/targets.py   the harness dict: TARGETS, TARGET_SCHEMA,
                                 default_target(), libc_dir(target)

The output is deterministic: JSON key order is kept, flag and source
lists are copied in order, and no timestamp or build path appears, so
the committed copies can be compared byte for byte.

    python3 scripts/gen_targets.py             # write the repo copies
    python3 scripts/gen_targets.py --check     # regenerate in memory and
                                               # diff against the
                                               # committed copies, writing
                                               # nothing
    python3 scripts/gen_targets.py --out-cmake <build>/targets.cmake
                                               # write mode with the
                                               # CMake file redirected
                                               # into the build tree

--out-h/--out-cmake/--out-py override the default output paths; the
unspecified ones keep their repository location. CMakeLists.txt runs
--check at configure to refuse a stale generated file, then the write
mode to place the targets.cmake it includes.
"""

import argparse
import difflib
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SPEC = os.path.join(ROOT, "src", "targets.json")
DEFAULT_H = os.path.join(ROOT, "src", "targets.h")
DEFAULT_CMAKE = os.path.join(ROOT, "cmake", "targets.cmake")
DEFAULT_PY = os.path.join(ROOT, "test", "freestanding", "targets.py")

SCHEMA_VERSION = 1

# The target whose pre-target builds left libgs_c.a and crt0.o in the search
# root itself: libc_dir's flat fall-back serves it alone. The driver's
# candidate list adds it, and additionally any directory named after the
# target itself (GOOSE_LIBC_PATH may point straight at one); every other
# root only offers the per-target subdirectory.
FLAT_FALLBACK_TARGET = "x86_64-linux"

# The per-target fields every representation carries, in this order.
# program_cflags/program_link_flags are what the driver compiles and
# links a goose program with: the shared freestanding set plus the
# target's own additions (-fcf-protection=none on x86-64,
# -mno-outline-atomics on aarch64, -march=rv32imc -mabi=ilp32 on
# riscv32, -mabi=call0 -mlongcalls -mtext-section-literals on xtensa),
# while cflags/link_flags are the library's own build flags.
# import_dlls/import_dlls_dir_env (os=windows only) name the DLLs the
# link line imports directly and the environment variable holding the
# directory they come from (design S8 4.15). They are exposed to the
# harness (test/freestanding/targets.py, the whole per-target dict)
# and to CMake (cmake/targets.cmake, the link probe), but NOT to the
# C++ TargetSpec: the driver stage does not link PE images until S9,
# and a field the driver cannot act on must not invite it to.
FIELDS = ["name", "arch", "os", "default_cc", "cflags", "link_flags",
          "program_cflags", "program_link_flags",
          "crt0", "crt0_src", "lib_sources", "qemu", "machine",
          "elf_machine", "pending_sources",
          "import_dlls", "import_dlls_dir_env"]

# CMAKE_SYSTEM_PROCESSOR values that select a target of an arch; the
# x86-64 pattern is the one the root CMakeLists has always used. The
# Xtensa triple is xtensa-esp-elf (the xtensa-esp32-elf-* driver's
# -dumpmachine), so a prefix, not an exact name, selects it.
HOST_ARCH_PATTERNS = {
    "x86_64": "^(x86_64|AMD64|amd64)$",
    "aarch64": "^(aarch64|arm64)$",
    "riscv32": "^(riscv32|rv32)$",
    "xtensa": "^xtensa",
}


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def check_pending_sources(spec):
    """Every lib_sources path is either in the tree or declared in the
    target's pending_sources (the files the port tasks 7-12 will add);
    every pending path must still be missing, or the pending list is
    stale. The predicate looks at the tree only, never at the machine
    running the generator, so a native aarch64 configure behaves exactly
    like an x86-64 one. The GS_HOST_TARGET chain in the generated CMake
    file is the one place where the host does matter."""
    root = os.path.join(ROOT, "src", "libgs_c")
    for target in spec["targets"]:
        pending = set(target["pending_sources"])
        missing = [path for path in target["lib_sources"]
                   if path not in pending
                   and not os.path.isfile(os.path.join(root, path))]
        if missing:
            raise RuntimeError("target %r lists these lib_sources that are "
                               "neither in src/libgs_c nor in "
                               "pending_sources: " % (target["name"])
                               + ", ".join(missing))
        arrived = [path for path in target["pending_sources"]
                   if os.path.isfile(os.path.join(root, path))]
        if arrived:
            raise RuntimeError("target %r: pending_sources are stale, the "
                               "creating task added them: "
                               % (target["name"]) + ", ".join(arrived))


def c_string(value):
    """A JSON string as a C/C++ string literal (JSON's escapes are C's)."""
    return json.dumps(value)


def load_spec():
    """Read src/targets.json and reject a schema the generator cannot map."""
    try:
        with open(SPEC, encoding="utf-8") as f:
            spec = json.load(f)
    except (OSError, ValueError) as e:
        raise RuntimeError("cannot read " + os.path.relpath(SPEC, ROOT)
                           + ": " + str(e))
    if spec.get("schema_version") != SCHEMA_VERSION:
        raise RuntimeError("schema_version %r: gen_targets.py reads version %d only"
                           % (spec.get("schema_version"), SCHEMA_VERSION))
    targets = spec.get("targets")
    if not isinstance(targets, list) or not targets:
        raise RuntimeError("targets is not a non-empty list")
    names = []
    for target in targets:
        missing = [field for field in FIELDS if field not in target]
        if missing:
            raise RuntimeError("target %r has no %s"
                               % (target.get("name"), ", ".join(missing)))
        name = target["name"]
        if not isinstance(name, str) or not name:
            raise RuntimeError("a target name is not a string: %r" % (name,))
        if name in names:
            raise RuntimeError("duplicate target name " + repr(name))
        names.append(name)
        if target["arch"] not in HOST_ARCH_PATTERNS:
            raise RuntimeError("target %r has arch %r, which maps to no "
                               "host processor pattern" % (name, target["arch"]))
        for field in ("cflags", "link_flags", "program_cflags",
                      "program_link_flags"):
            value = target[field]
            # A joined string of flags iterates as single characters and
            # would pass an element-only check; it is a schema error.
            if not isinstance(value, list):
                raise RuntimeError("target %r: %s is not a list of flags, "
                                   "it is %r" % (name, field, value))
            if not all(isinstance(item, str) and item for item in value):
                raise RuntimeError("target %r: %s is not a list of non-empty "
                                   "strings" % (name, field))
        for field in ("lib_sources", "pending_sources"):
            value = target[field]
            if not isinstance(value, list):
                raise RuntimeError("target %r: %s is not a list of source "
                                   "paths, it is %r" % (name, field, value))
            if not all(isinstance(item, str) and item for item in value):
                raise RuntimeError("target %r: %s is not a list of non-empty "
                                   "strings" % (name, field))
        if not target["lib_sources"]:
            raise RuntimeError("target %r has an empty lib_sources" % name)
        outside = [path for path in target["pending_sources"]
                   if path not in target["lib_sources"]]
        if outside:
            raise RuntimeError("target %r: pending_sources lists paths that "
                               "are not in lib_sources: " % name
                               + ", ".join(outside))
        if not isinstance(target["elf_machine"], str) \
                or not (target["elf_machine"].startswith("0x")
                        or target["elf_machine"] == "pe"):
            raise RuntimeError("target %r: elf_machine %r is neither a hex "
                               "string like 0x3e nor the pe sentinel of an "
                               "os=windows target" % (name, target["elf_machine"]))
        for field in ("import_dlls",):
            value = target[field]
            if not isinstance(value, list) \
                    or not all(isinstance(item, str) and item for item in value):
                raise RuntimeError("target %r: %s is not a list of non-empty "
                                   "strings" % (name, field))
        if target["import_dlls"] and not target["import_dlls_dir_env"]:
            raise RuntimeError("target %r: import_dlls without the "
                               "import_dlls_dir_env that locates them" % name)
        if not isinstance(target["import_dlls_dir_env"], str):
            raise RuntimeError("target %r: import_dlls_dir_env is not a "
                               "string" % name)
    if spec.get("default_target") not in names:
        raise RuntimeError("default_target %r is not one of %r"
                           % (spec.get("default_target"), names))
    check_pending_sources(spec)
    return spec


def cmake_variable(name):
    """The CMake variable stem for a target name: aarch64-none -> AARCH64_NONE."""
    return name.upper().replace("-", "_")


def c_identifier(name):
    """The C identifier stem for a target name: aarch64-none -> aarch64_none."""
    return name.replace("-", "_")


# The PE/COFF machine of an os=windows target, emitted for the uint16_t
# elf_machine of the C++ view: the JSON carries the "pe" sentinel (the
# harness branches on it), the C++ table keeps a number.
PE_MACHINE = "0x8664"


def h_machine(target):
    machine = target["elf_machine"]
    return PE_MACHINE if machine == "pe" else machine


def render_h(spec):
    """src/targets.h: the table the driver compiles into one translation unit."""
    out = ["// Generated by scripts/gen_targets.py from src/targets.json: the build"]
    out.append("// target profiles. Do not edit; change the JSON and run the generator.")
    out.append("// Include it in exactly one translation unit (src/main.cpp), as")
    out.append("// jit_symbols.inc is included in one: the definitions below are not")
    out.append("// inline. The cflags, link_flags, program_cflags,")
    out.append("// program_link_flags and pending_sources arrays end with NULL.")
    out.append("")
    out.append("#pragma once")
    out.append("")
    out.append("#include <cstddef>")
    out.append("#include <cstdint>")
    out.append("#include <cstring>")
    out.append("")
    out.append("// The one target whose pre-target search root held its artifacts")
    out.append("// directly; FindGsLibc takes flat candidates for it (and for any")
    out.append("// directory named after the target). Everything else needs the")
    out.append("// subdirectory. The same constant drives libc_dir in the Python")
    out.append("// view.")
    out.append("#define GS_FLAT_TARGET " + c_string(FLAT_FALLBACK_TARGET))
    out.append("")
    out.append("struct TargetSpec {")
    out.append("    const char* name;")
    out.append("    const char* arch;")
    out.append("    const char* os;")
    out.append("    const char* default_cc;")
    out.append("    const char* const* cflags;")
    out.append("    const char* const* link_flags;")
    out.append("    // The flags the driver compiles and links a goose program")
    out.append("    // with under --freestanding: the shared set plus this")
    out.append("    // target's own additions, as opposed to cflags/link_flags,")
    out.append("    // which build the library itself.")
    out.append("    const char* const* program_cflags;")
    out.append("    const char* const* program_link_flags;")
    out.append("    const char* crt0;")
    out.append("    const char* crt0_src;")
    out.append("    // The library's sources as one ';'-joined list of paths relative")
    out.append("    // to src/libgs_c; cmake/targets.cmake carries the list proper.")
    out.append("    const char* lib_sources;")
    out.append("    const char* qemu;")
    out.append("    const char* machine;")
    out.append("    // The numeric machine of the target's image: the ELF e_machine,")
    out.append("    // or - for an os=windows target, whose JSON sentinel is \"pe\" -")
    out.append("    // the PE/COFF machine of the PE image (0x8664 for PE32+ x86-64).")
    out.append("    // The C++ driver never reads it for PE targets; only run.py's PE")
    out.append("    // branch checks it. For a PE target the value is a sentinel, not")
    out.append("    // an ELF machine, and ElfIsMachine is never called.")
    out.append("    uint16_t elf_machine;")
    out.append("    // lib_sources paths that are not in the tree yet; the port")
    out.append("    // tasks add them, and the generator refuses a stale list.")
    out.append("    const char* const* pending_sources;")
    out.append("};")
    out.append("")
    out.append("extern const TargetSpec kTargets[];")
    out.append("extern const size_t kTargetCount;")
    out.append("const TargetSpec* FindTargetSpec(const char* name);")
    out.append("")
    for target in spec["targets"]:
        stem = c_identifier(target["name"])
        for field in ("cflags", "link_flags", "program_cflags",
                      "program_link_flags", "pending_sources"):
            out.append("static const char* const gs_%s_%s[] = {" % (stem, field))
            for item in target[field]:
                out.append("    " + c_string(item) + ",")
            out.append("    NULL,")
            out.append("};")
            out.append("")
    out.append("const TargetSpec kTargets[] = {")
    for target in spec["targets"]:
        stem = c_identifier(target["name"])
        out.append("    {")
        out.append("        %s, %s, %s, %s," % (
            c_string(target["name"]), c_string(target["arch"]),
            c_string(target["os"]), c_string(target["default_cc"])))
        out.append("        gs_%s_cflags, gs_%s_link_flags," % (stem, stem))
        out.append("        gs_%s_program_cflags, gs_%s_program_link_flags,"
                   % (stem, stem))
        out.append("        %s, %s," % (c_string(target["crt0"]),
                                        c_string(target["crt0_src"])))
        out.append("        %s," % c_string(";".join(target["lib_sources"])))
        out.append("        %s, %s, %s," % (
            c_string(target["qemu"]), c_string(target["machine"]),
            h_machine(target)))
        out.append("        gs_%s_pending_sources," % stem)
        out.append("    },")
    out.append("};")
    out.append("")
    out.append("const size_t kTargetCount = sizeof(kTargets) / sizeof(kTargets[0]);")
    out.append("")
    out.append("const TargetSpec* FindTargetSpec(const char* name) {")
    out.append("    for (size_t i = 0; i < kTargetCount; ++i)")
    out.append("        if (std::strcmp(kTargets[i].name, name) == 0)")
    out.append("            return &kTargets[i];")
    out.append("    return nullptr;")
    out.append("}")
    out.append("")
    return "\n".join(out)


def render_cmake(spec):
    """cmake/targets.cmake: the variables CMake reads for the target builds."""
    out = ["# Generated by scripts/gen_targets.py from src/targets.json: the build"]
    out.append("# target profiles. Do not edit; change the JSON and run the generator.")
    out.append("")
    out.append("set(GS_TARGET_NAMES %s)"
               % c_string(";".join(t["name"] for t in spec["targets"])))
    out.append("")
    for target in spec["targets"]:
        stem = cmake_variable(target["name"])
        out.append("set(GS_TARGET_%s_ARCH %s)" % (stem, c_string(target["arch"])))
        out.append("set(GS_TARGET_%s_OS %s)" % (stem, c_string(target["os"])))
        out.append("set(GS_TARGET_%s_CC %s)"
                   % (stem, c_string(target["default_cc"])))
        out.append("set(GS_TARGET_%s_CFLAGS %s)"
                   % (stem, c_string(";".join(target["cflags"]))))
        out.append("set(GS_TARGET_%s_LINK %s)"
                   % (stem, c_string(";".join(target["link_flags"]))))
        out.append("set(GS_TARGET_%s_PROGRAM_CFLAGS %s)"
                   % (stem, c_string(";".join(target["program_cflags"]))))
        out.append("set(GS_TARGET_%s_PROGRAM_LINK %s)"
                   % (stem, c_string(";".join(target["program_link_flags"]))))
        out.append("set(GS_TARGET_%s_CRT0 %s)" % (stem, c_string(target["crt0"])))
        out.append("set(GS_TARGET_%s_CRT0_SRC %s)"
                   % (stem, c_string(target["crt0_src"])))
        out.append("set(GS_TARGET_%s_LIB_SOURCES %s)"
                   % (stem, c_string(";".join(target["lib_sources"]))))
        out.append("set(GS_TARGET_%s_QEMU %s)" % (stem, c_string(target["qemu"])))
        out.append("set(GS_TARGET_%s_MACHINE %s)"
                   % (stem, c_string(target["machine"])))
        out.append("set(GS_TARGET_%s_ELF_MACHINE %s)"
                   % (stem, c_string(target["elf_machine"])))
        out.append("set(GS_TARGET_%s_IMPORT_DLLS %s)"
                   % (stem, c_string(";".join(target["import_dlls"]))))
        out.append("set(GS_TARGET_%s_IMPORT_DLLS_DIR_ENV %s)"
                   % (stem, c_string(target["import_dlls_dir_env"])))
        out.append("set(GS_TARGET_%s_PENDING_SOURCES %s)"
                   % (stem, c_string(";".join(target["pending_sources"]))))
        out.append("")
    # The host's target: the first Linux target whose arch matches the host
    # processor, empty on a host that builds no libgs_c. Bare-metal targets
    # never run the host, so only os "linux" takes part.
    out.append("# GS_HOST_TARGET: the target of the host this build tree configures")
    out.append("# on, empty where no Linux target matches. libgs_c's artifacts live")
    out.append("# under build/libgs_c/${GS_HOST_TARGET}.")
    out.append("set(GS_HOST_TARGET \"\")")
    out.append("if(CMAKE_SYSTEM_NAME STREQUAL \"Linux\")")
    linux = [t for t in spec["targets"] if t["os"] == "linux"]
    for i, target in enumerate(linux):
        branch = "if" if i == 0 else "elseif"
        out.append("    %s(CMAKE_SYSTEM_PROCESSOR MATCHES \"%s\")"
                   % (branch, HOST_ARCH_PATTERNS[target["arch"]]))
        out.append("        set(GS_HOST_TARGET %s)" % c_string(target["name"]))
    if linux:
        out.append("    endif()")
    out.append("endif()")
    out.append("")
    return "\n".join(out)


def render_py(spec):
    """test/freestanding/targets.py: the dict run.py and check.py build flags,
    paths and the qemu prefix from, and libc_dir, the per-target artifact
    directory with the flat fall-back for the one legacy target."""
    targets = {t["name"]: t for t in spec["targets"]}
    out = ["# Generated by scripts/gen_targets.py from src/targets.json: the build"]
    out.append("# target profiles. Do not edit; change the JSON and run the generator.")
    out.append("")
    out.append("import os")
    out.append("")
    out.append('TARGET_SCHEMA = "%s"' % spec["schema_version"])
    out.append("")
    out.append("# The one target that may still take a search root holding its")
    out.append("# artifacts directly: the pre-target layout. libc_dir falls back")
    out.append("# to it; every other target needs its own subdirectory.")
    out.append("FLAT_TARGET = %s" % c_string(FLAT_FALLBACK_TARGET))
    out.append("")
    out.append("TARGETS = " + json.dumps(targets, indent=2))
    out.append("")
    out.append('_HERE = os.path.dirname(os.path.abspath(__file__))')
    out.append('_ROOT = os.path.dirname(os.path.dirname(_HERE))')
    out.append('BUILD = os.path.join(_ROOT, "build")')
    out.append("")
    out.append("def default_target():")
    out.append("    return %s" % c_string(spec["default_target"]))
    out.append("")
    out.append("def libc_dir(target, root=None):")
    out.append('    """The directory holding a target\'s libgs_c.a, crt0.o and')
    out.append("    libgs_c.sym. Builds place them under <root>/libgs_c/<target>/;")
    out.append("    FLAT_TARGET additionally accepts the pre-target layout of a")
    out.append("    <root> that holds libgs_c.a directly. `root` defaults to the")
    out.append('    repository build directory."""')
    out.append("    base = BUILD if root is None else root")
    out.append('    per = os.path.join(base, "libgs_c", target)')
    out.append("    if os.path.isdir(per):")
    out.append("        return per")
    out.append("    if target == FLAT_TARGET \\")
    out.append('            and os.path.isfile(os.path.join(base, "libgs_c.a")):')
    out.append("        return base")
    out.append("    return per")
    out.append("")
    return "\n".join(out)


def render(spec):
    return {"h": render_h(spec), "cmake": render_cmake(spec),
            "py": render_py(spec)}


def rel(path):
    return os.path.relpath(path, ROOT)


def check(texts):
    """Fail with a unified diff if a committed generated file is not what
    the JSON now produces. Reads the repository paths, not --out overrides."""
    committed = {"h": DEFAULT_H, "cmake": DEFAULT_CMAKE, "py": DEFAULT_PY}
    bad = []
    for key, path in committed.items():
        try:
            with open(path, encoding="utf-8") as f:
                existing = f.read()
        except FileNotFoundError:
            existing = ""
        if existing != texts[key]:
            bad.append(key)
            sys.stdout.write("FAIL: %s is not what src/targets.json generates\n"
                             % rel(path))
            for line in difflib.unified_diff(
                    existing.splitlines(keepends=True),
                    texts[key].splitlines(keepends=True),
                    fromfile=rel(path), tofile=rel(path) + " (generated)"):
                sys.stdout.write(line)
    return not bad


def write_outs(texts, paths):
    """Write every representation, replacing contents that differ only; the
    bytes are deterministic, so an up-to-date tree sees no change."""
    for key, path in paths.items():
        data = texts[key]
        try:
            with open(path, encoding="utf-8") as f:
                if f.read() == data:
                    continue
        except FileNotFoundError:
            pass
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(data)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out-h", default=DEFAULT_H,
                        help="where src/targets.h goes (default: the repo)")
    parser.add_argument("--out-cmake", default=DEFAULT_CMAKE,
                        help="where cmake/targets.cmake goes (default: the repo)")
    parser.add_argument("--out-py", default=DEFAULT_PY,
                        help="where test/freestanding/targets.py goes "
                             "(default: the repo)")
    parser.add_argument("--check", action="store_true",
                        help="regenerate and compare with the committed copies; "
                             "write nothing")
    args = parser.parse_args(argv)
    try:
        spec = load_spec()
    except RuntimeError as e:
        return fail(str(e))
    texts = render(spec)
    if args.check:
        if not check(texts):
            return fail("the generated target files are stale; run "
                        "python3 scripts/gen_targets.py and commit the result")
        return 0
    write_outs(texts, {"h": args.out_h, "cmake": args.out_cmake,
                       "py": args.out_py})
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
