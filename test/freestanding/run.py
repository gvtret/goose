#!/usr/bin/env python3
"""Harness for the freestanding libgs_c fixtures.

A fixture is a C program linked without the system libc: the program
object, crt0.o and libgs_c.a from the compiler build directory.
"""

import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.join(ROOT, "build")
LIBGS_INCLUDE = os.path.join(ROOT, "src", "libgs_c", "include")

CC = os.environ.get("CC", "cc")

# Global Constraints: the freestanding compile and link flags.
CFLAGS = [
    "-std=c11",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-U_FORTIFY_SOURCE",
    "-fno-pic",
    "-fno-pie",
    "-fno-asynchronous-unwind-tables",
    "-fno-unwind-tables",
    "-fcf-protection=none",
    "-fno-ident",
    "-ftls-model=local-exec",
    "-ffunction-sections",
    "-fdata-sections",
    "-ffp-contract=off",
]
LDFLAGS = [
    "-nostdlib",
    "-nostartfiles",
    "-static",
    "-no-pie",
    "-Wl,-e,_start",
    "-Wl,--build-id=none",
    "-Wl,--gc-sections",
]

# stdout each fixture is expected to produce; a fixture not listed here
# only has to exit 0.
EXPECTED = {
    "t_hello": "ok hello\n",
}

_include_flags = None


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def include_flags():
    """The compiler's internal headers (stddef.h, stdarg.h) and ours."""
    global _include_flags
    if _include_flags is None:
        proc = subprocess.run([CC, "-print-file-name=include"],
                              capture_output=True, text=True)
        if proc.returncode != 0 or not os.path.isdir(proc.stdout.strip()):
            raise SystemExit("FAIL: cannot find the internal include "
                             "directory of " + CC)
        _include_flags = ["-nostdinc", "-isystem", proc.stdout.strip(),
                          "-isystem", LIBGS_INCLUDE]
    return _include_flags


def build(exe, name):
    src = os.path.join(HERE, name + ".c")
    if not os.path.exists(src):
        return "no such fixture: " + src
    for artifact in ("libgs_c.a", "crt0.o"):
        path = os.path.join(BUILD, artifact)
        if not os.path.exists(path):
            return ("missing build/" + artifact +
                    "; build the library first (cmake -B build)")
    cmd = ([CC] + CFLAGS + include_flags() + LDFLAGS +
           [src, os.path.join(BUILD, "crt0.o"),
            os.path.join(BUILD, "libgs_c.a"), "-o", exe])
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        return "cc failed:\n" + proc.stdout + proc.stderr
    return None


def elf_check(exe):
    """A freestanding program: no dynamic loader and no shared libraries."""
    proc = subprocess.run(["readelf", "-l", "--wide", exe],
                          capture_output=True, text=True)
    if proc.returncode != 0:
        return "readelf -l failed: " + proc.stderr.strip()
    if "INTERP" in proc.stdout:
        return "ELF has an INTERP program header"
    proc = subprocess.run(["readelf", "-d", "--wide", exe],
                          capture_output=True, text=True)
    if proc.returncode != 0:
        return "readelf -d failed: " + proc.stderr.strip()
    if "NEEDED" in proc.stdout:
        return "ELF has a NEEDED entry"
    proc = subprocess.run(["readelf", "-h", "--wide", exe],
                          capture_output=True, text=True)
    if proc.returncode != 0:
        return "readelf -h failed: " + proc.stderr.strip()
    if "EXEC" not in proc.stdout:
        return "ELF is not a non-PIE executable"
    return None


def run_fixture(name, check_elf):
    src = os.path.join(HERE, name + ".c")
    if not os.path.exists(src):
        return fail("no such fixture: " + src)
    with tempfile.TemporaryDirectory(prefix="gs-fixture-") as tmp:
        exe = os.path.join(tmp, name)
        error = build(exe, name)
        if error:
            return fail(error)
        if check_elf:
            error = elf_check(exe)
            if error:
                return fail(error)
            print("ELF: no INTERP, no NEEDED")
        proc = subprocess.run([exe], cwd=tmp, capture_output=True,
                              text=True, timeout=60)
        if proc.returncode != 0:
            return fail("%s exited %d: stdout=%r stderr=%r"
                        % (name, proc.returncode, proc.stdout, proc.stderr))
        expected = EXPECTED.get(name)
        if expected is not None and proc.stdout != expected:
            return fail("%s: stdout %r != %r"
                        % (name, proc.stdout, expected))
        if expected is not None:
            print("PASS %s: %s" % (name, expected.strip()))
        else:
            print("PASS %s: exit 0" % name)
    return 0


def main(argv):
    parser = argparse.ArgumentParser(
        description="Build and run a freestanding libgs_c fixture.")
    parser.add_argument("--fixture", metavar="NAME", required=True,
                        help="fixture to build and run, e.g. t_hello")
    parser.add_argument("--check-elf", action="store_true",
                        help="require a static non-PIE ELF without libc")
    args = parser.parse_args(argv)
    return run_fixture(args.fixture, args.check_elf)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
