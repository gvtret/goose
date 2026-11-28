#!/usr/bin/env python3
"""Check how the driver discovers the freestanding artifacts of its target.

It builds nothing: it runs `goose build --freestanding --dry-run` on a probe
with GOOSE_LIBC_PATH set, first to the per-target root build/libgs_c (the
target's subdirectory must be found), then to a flat directory without any
subdirectory (the pre-target fall-back, which for the default target must
keep working). It checks the build's target crt0.o has the target's numeric
elf_machine, then plants a foreign aarch64 crt0.o, and a foreign archive
made from one, into the target directory: each must be rejected with "not
this target" - the directory name is not evidence, the ELF header is. The
foreign object is compiled here with aarch64-linux-gnu-gcc; without that
cross-compiler the test fails loudly, it never skips. Finally it exercises
targets.libc_dir, the harness view of the same layout.
"""

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

import targets  # noqa: E402  (generated: TARGETS, default_target, libc_dir)

BUILD = os.path.join(ROOT, "build")
GOOSE = os.path.join(BUILD, "goose")
INCLUDE = os.path.join(ROOT, "src", "libgs_c", "include")
X86_MACHINE = 0x3e
AARCH64_MACHINE = 0xB7
AARCH64_CC = "aarch64-linux-gnu-gcc"

# The driver builds the host's target; until --target exists that is the
# table's default, and on the hosts that build libgs_c today it is x86_64.
TARGET = targets.default_target()


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def run(cmd, **kwargs):
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120,
                          **kwargs)
    return proc.returncode, proc.stdout + proc.stderr


def elf_head(path):
    with open(path, "rb") as f:
        return f.read(20)


def elf_machine(head):
    """e_machine of a 20-byte ELF header: bytes 18-19, little-endian."""
    require(head[:4] == b"\x7fELF", "not an ELF header: " + repr(head[:4]))
    return head[18] | (head[19] << 8)


def goose_dryrun(libc_path, tmp):
    """`goose build --freestanding --dry-run` on a probe, with GOOSE_LIBC_PATH
    at `libc_path` and the GOOSE_LIBC_* overrides and the GOOSE_HOME of the
    developer's tree kept out of the environment."""
    env = {k: v for k, v in os.environ.items()
           if not k.startswith("GOOSE_LIBC_")}
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    env["GOOSE_LIBC_PATH"] = libc_path
    probe = os.path.join(tmp, "probe.goose")
    with open(probe, "w") as f:
        f.write("fn main() {}\n")
    return run([GOOSE, "build", "--freestanding", "--dry-run", probe],
               cwd=tmp, env=env)


def build_foreign_object(tmp):
    """An aarch64 object: gcc -c of an empty assembly file. Its e_machine
    must be 0xb7, or the planted artifacts prove nothing."""
    if not shutil.which(AARCH64_CC):
        raise RuntimeError(AARCH64_CC + " is not installed: the rejection "
                           "cases cannot be built (fail, not skip)")
    src = os.path.join(tmp, "foreign.S")
    with open(src, "w") as f:
        f.write("\n")
    obj = os.path.join(tmp, "foreign.o")
    code, out = run([AARCH64_CC, "-c", src, "-o", obj])
    require(code == 0, AARCH64_CC + " failed:\n" + out)
    require(elf_machine(elf_head(obj)) == AARCH64_MACHINE,
            "the cross object is not aarch64")
    return obj


def main():
    if not os.path.isfile(GOOSE):
        return fail("missing " + GOOSE + "; build the compiler first "
                    "(cmake -B build)")
    per_target = os.path.join(BUILD, "libgs_c", TARGET)
    work = tempfile.mkdtemp(prefix="gs-disc-")
    try:
        # (a) The per-target root: GOOSE_LIBC_PATH at build/libgs_c, which
        # holds the target's subdirectory, must reach the artifacts inside
        # it: the dry-run names them on the link command.
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            code, out = goose_dryrun(os.path.join(BUILD, "libgs_c"), tmp)
            require(code == 0, "dry-run with the target root failed:\n" + out)
            for fragment in (os.path.join(per_target, "libgs_c.a"),
                             os.path.join(per_target, "crt0.o")):
                require(fragment in out,
                        "the dry-run link line lacks " + fragment + ":\n" + out)
        print("PASS discovery: GOOSE_LIBC_PATH root finds the target "
              "subdirectory")

        # (b) The flat form still works for the x86-64 target: a directory
        # holding libgs_c.a, crt0.o and include/ with no subdirectory.
        # (Foreign targets take no flat form: their artifacts would fail
        # the e_machine check, which cases (d) and (e) drive.)
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            flat = os.path.join(tmp, "flat")
            os.makedirs(flat)
            shutil.copy2(os.path.join(per_target, "libgs_c.a"), flat)
            shutil.copy2(os.path.join(per_target, "crt0.o"), flat)
            os.symlink(INCLUDE, os.path.join(flat, "include"))
            code, out = goose_dryrun(flat, tmp)
            require(code == 0, "dry-run with a flat directory failed:\n" + out)
            require(os.path.join(flat, "libgs_c.a") in out,
                    "the flat directory was not used:\n" + out)
        print("PASS discovery: the flat fall-back works for " + TARGET)

        # (c) The target directory's crt0.o carries the target's numeric
        # elf_machine (bytes 18-19 little-endian, never readelf's text).
        crt0 = os.path.join(per_target, "crt0.o")
        require(os.path.isfile(crt0), "no crt0.o at " + crt0)
        found = elf_machine(elf_head(crt0))
        expected = int(targets.TARGETS[TARGET]["elf_machine"], 16)
        require(found == expected,
                "crt0.o is e_machine 0x%x, target %s is %s"
                % (found, TARGET, targets.TARGETS[TARGET]["elf_machine"]))
        require(TARGET != "x86_64-linux" or found == X86_MACHINE,
                "the x86 target crt0.o must be 0x3e")
        print("PASS discovery: the target crt0.o has e_machine 0x%x" % found)

        # (d) A foreign crt0.o in the target directory: the dry-run must
        # refuse with "not this target", naming the path; the correct
        # archive in the same directory may not carry it.
        foreign = build_foreign_object(work)
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            root = os.path.join(tmp, "libgs_c")
            shutil.copytree(per_target, os.path.join(root, TARGET))
            shutil.copy2(foreign, os.path.join(root, TARGET, "crt0.o"))
            os.symlink(INCLUDE, os.path.join(root, "include"))
            code, out = goose_dryrun(root, tmp)
            require(code != 0,
                    "a foreign crt0.o was accepted:\n" + out)
            require("not this target" in out,
                    "the refusal does not say 'not this target':\n" + out)
            require(os.path.join(TARGET, "crt0.o") in out,
                    "the refusal does not name the crt0.o path:\n" + out)
        print("PASS discovery: a foreign crt0.o is rejected")

        # (e) A foreign archive in the target directory, the crt0.o left
        # correct: the archive is checked through its first member, so the
        # directory name being right does not let it through.
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            root = os.path.join(tmp, "libgs_c")
            shutil.copytree(per_target, os.path.join(root, TARGET))
            bad = os.path.join(work, "bad.a")
            code, out = run(["ar", "qc", bad, foreign])
            require(code == 0, "ar qc failed:\n" + out)
            shutil.copy2(bad, os.path.join(root, TARGET, "libgs_c.a"))
            os.symlink(INCLUDE, os.path.join(root, "include"))
            code, out = goose_dryrun(root, tmp)
            require(code != 0, "a foreign libgs_c.a was accepted:\n" + out)
            require("not this target" in out,
                    "the refusal does not say 'not this target':\n" + out)
            require(os.path.join(TARGET, "libgs_c.a") in out,
                    "the refusal does not name the archive path:\n" + out)
        print("PASS discovery: a foreign archive is rejected")

        # (f) targets.libc_dir: the per-target directory when it exists,
        # the flat root only as the x86_64-linux fall-back.
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            per = os.path.join(tmp, "libgs_c", "x86_64-linux")
            os.makedirs(per)
            require(targets.libc_dir("x86_64-linux", tmp) == per,
                    "libc_dir ignored the per-target directory")
            foreign_per = targets.libc_dir("aarch64-linux", tmp)
            require(foreign_per == os.path.join(tmp, "libgs_c", "aarch64-linux"),
                    "libc_dir must name the target's own directory")
            flat = os.path.join(tmp, "flat")
            os.makedirs(flat)
            for name in ("libgs_c.a", "crt0.o"):
                shutil.copy2(os.path.join(per_target, name), flat)
            require(targets.libc_dir("x86_64-linux", flat) == flat,
                    "libc_dir lost the flat fall-back for x86_64-linux")
            require(targets.libc_dir("aarch64-linux", flat)
                    == os.path.join(flat, "libgs_c", "aarch64-linux"),
                    "libc_dir took the flat fall-back for a foreign target")
        print("PASS discovery: targets.libc_dir resolves the per-target "
              "layout with the x86 fall-back")
    except RuntimeError as e:
        return fail(str(e))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
