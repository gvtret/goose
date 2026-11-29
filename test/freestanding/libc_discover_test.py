#!/usr/bin/env python3
"""Check how the driver discovers the freestanding artifacts of its target.

It builds nothing: it runs `goose build --freestanding --dry-run` on a probe
with GOOSE_LIBC_PATH set, first to the per-target root build/libgs_c (the
target's subdirectory must be found), then to a flat directory without any
subdirectory (the pre-target fall-back, which for the default target must
keep working). A tree holding both a stale flat archive and the per-target
subdirectory must name the fresh one: per-target candidates take priority
over flat candidates across all roots, so the search of a stale build root
cannot mask the artifacts CMake moved. It checks the build's target crt0.o
has the target's numeric elf_machine, then plants a foreign aarch64 crt0.o,
and a foreign archive made from one, into the target directory: each must be
rejected with "not this target" - the directory name is not evidence, the
ELF header is. A flat directory of foreign-architecture files is likewise
not accepted as the fall-back, while a directory named after the target is
(every root that IS the target's own directory takes its files directly).
The flat candidates that survive are the x86-64 legacy root and directories
named for the target - the same rule targets.libc_dir encodes. The foreign
object is compiled here with aarch64-linux-gnu-gcc; without that
cross-compiler the test fails loudly, it never skips. The cases that
inspect a search root of their own run a copy of the compiler from an
isolated directory, because the real build tree's per-target artifacts
would otherwise win the per-target pass from the roots beside the binary.
The last cases read the cross artifacts CMake built: the aarch64 archive
must hold the stage list of cmake/libgs_c_cross.cmake under flat unique
member names (`ar` keeps only base names, so os/linux/file.c and
stdio/file.c would collide as file.c.o), every member's numeric
e_machine must be the target's 0xb7 read from the ELF bytes (not from
readelf's version-owned wording), and the target's crt0.o and
libgs_c.sym must sit beside it.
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


def relocated_goose(root):
    """A copy of the built compiler two directories deep of `root`: the
    search starts beside the binary, and an isolated tree keeps the real
    build tree's per-target artifacts from answering before the candidate
    under test. Nothing but a goose binary is needed for a dry-run."""
    bindir = os.path.join(root, "run", "goosebin")
    os.makedirs(bindir, exist_ok=True)
    exe = os.path.join(bindir, "goose")
    shutil.copy2(GOOSE, exe)
    return exe


def goose_dryrun(libc_path, tmp, exe=None):
    """`goose build --freestanding --dry-run` on a probe, with GOOSE_LIBC_PATH
    at `libc_path` (None leaves the variable out, as for a tree that must
    answer from its own directories) and the GOOSE_LIBC_* overrides and the
    GOOSE_HOME of the developer's tree kept out of the environment."""
    env = {k: v for k, v in os.environ.items()
           if not k.startswith("GOOSE_LIBC_")}
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    if libc_path is not None:
        env["GOOSE_LIBC_PATH"] = libc_path
    probe = os.path.join(tmp, "probe.goose")
    with open(probe, "w") as f:
        f.write("fn main() {}\n")
    return run([exe or GOOSE, "build", "--freestanding", "--dry-run", probe],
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


def cross_stage_sources():
    """The stage list cmake/libgs_c_cross.cmake assembles the aarch64
    archive from. A missing file or a missing set() line is a failure,
    never a skip: the archive cases below have nothing to check against
    without it."""
    path = os.path.join(ROOT, "cmake", "libgs_c_cross.cmake")
    require(os.path.isfile(path), "missing " + path)
    with open(path, encoding="utf-8") as f:
        match = re.search(r'set\(GS_AARCH64_STAGE_SOURCES "([^"]*)"\)',
                          f.read())
    require(match,
            "cmake/libgs_c_cross.cmake sets no GS_AARCH64_STAGE_SOURCES")
    return match.group(1).split(";")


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
        # holding libgs_c.a, crt0.o and include/ with no subdirectory. The
        # compiler runs from an isolated copy: the real tree's per-target
        # artifacts win the per-target pass beside their own binary, and
        # that priority is exactly what case (g) pins.
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            exe = relocated_goose(tmp)
            flat = os.path.join(tmp, "flat")
            os.makedirs(flat)
            shutil.copy2(os.path.join(per_target, "libgs_c.a"), flat)
            shutil.copy2(os.path.join(per_target, "crt0.o"), flat)
            os.symlink(INCLUDE, os.path.join(flat, "include"))
            code, out = goose_dryrun(flat, tmp, exe)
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

        # (g) A stale tree where the compiler's own directory still holds
        # the flat pre-target artifacts beside the per-target subdirectory:
        # every root's <target>/ candidate is considered before any flat
        # one, so the fresh archive in libgs_c/<target>/ is named and the
        # stale flat file is not. (Both files are valid x86-64; only the
        # precedence distinguishes them, as the e_machine check cannot.)
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            exe = relocated_goose(tmp)
            bindir = os.path.dirname(exe)
            for name in ("libgs_c.a", "crt0.o"):
                shutil.copy2(os.path.join(per_target, name), bindir)
            os.symlink(INCLUDE, os.path.join(bindir, "include"))
            fresh = os.path.join(bindir, "libgs_c", TARGET)
            shutil.copytree(per_target, fresh)
            code, out = goose_dryrun(None, tmp, exe)
            require(code == 0, "dry-run in a stale-mixed tree failed:\n" + out)
            require(os.path.join(fresh, "libgs_c.a") in out,
                    "the per-target archive was not preferred:\n" + out)
            require(os.path.join(bindir, "libgs_c.a") not in out,
                    "the stale flat archive masked the per-target one:\n" + out)
        print("PASS discovery: the target subdirectory wins over a stale "
              "flat archive")

        # (h) A flat directory holding aarch64 artifacts is not accepted
        # as the fall-back of the x86-64 target: the e_machine check
        # refuses it whatever the layout. (For a foreign target the flat
        # candidate is additionally never added at all, the rule case (i)
        # and the generator's libc_dir state; that half becomes observable
        # only when --target names a foreign target.)
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            exe = relocated_goose(tmp)
            bindir = os.path.dirname(exe)
            bad = os.path.join(work, "flat-foreign.a")
            code, out = run(["ar", "qc", bad, foreign])
            require(code == 0, "ar qc failed:\n" + out)
            shutil.copy2(bad, os.path.join(bindir, "libgs_c.a"))
            shutil.copy2(foreign, os.path.join(bindir, "crt0.o"))
            os.symlink(INCLUDE, os.path.join(bindir, "include"))
            code, out = goose_dryrun(None, tmp, exe)
            require(code != 0,
                    "a flat directory of foreign artifacts was accepted:\n"
                    + out)
            require("not this target" in out,
                    "the refusal does not say 'not this target':\n" + out)
        print("PASS discovery: a foreign flat directory is not a fall-back")

        # (i) A directory whose name is the target's own answers directly
        # from it: GOOSE_LIBC_PATH may name the target's directory (the
        # per-target default this build configures, a package's
        # libgs_c/<target>/, or a hand-set root), and its flat file names
        # are then the target's files.
        with tempfile.TemporaryDirectory(prefix="gs-disc-") as tmp:
            exe = relocated_goose(tmp)
            named = os.path.join(tmp, "shipped", TARGET)
            os.makedirs(named)
            shutil.copy2(os.path.join(per_target, "libgs_c.a"), named)
            shutil.copy2(os.path.join(per_target, "crt0.o"), named)
            os.symlink(INCLUDE, os.path.join(named, "include"))
            code, out = goose_dryrun(named, tmp, exe)
            require(code == 0, "a directory named for the target failed:\n"
                    + out)
            require(os.path.join(named, "libgs_c.a") in out,
                    "the target-named directory was not used:\n" + out)
        print("PASS discovery: a directory named for the target is accepted")

        # (j) The cross archive of the task 4 mechanism: CMake assembles
        # build/libgs_c/aarch64-linux/libgs_c.a from the stage list in
        # cmake/libgs_c_cross.cmake with the target's own compiler. Every
        # member must carry the flat unique name `<dir>_<base>.o`: `ar`
        # stores base names only, and the host archive shows the cost -
        # os/linux/file.c and stdio/file.c are both file.c.o there.
        cross = os.path.join(BUILD, "libgs_c", "aarch64-linux")
        archive = os.path.join(cross, "libgs_c.a")
        require(os.path.isfile(archive),
                "the cross archive was not built: missing " + archive)
        stage = cross_stage_sources()
        require(stage, "GS_AARCH64_STAGE_SOURCES is empty")
        cross_libs = targets.TARGETS["aarch64-linux"]["lib_sources"]
        # Task 11 closes the port: the stage list is no longer a subset
        # waiting for more sources but exactly the target's whole
        # lib_sources, with nothing left pending. A source added to the
        # profile without reaching the archive (or dropped from the stage
        # list) fails here, before the build spends its time.
        require(len(stage) == len(set(stage)),
                "the aarch64 stage list repeats a source")
        require(set(stage) == set(cross_libs),
                "the aarch64 stage list and the target's lib_sources "
                "differ: only in the stage %r, only in lib_sources %r"
                % (sorted(set(stage) - set(cross_libs)),
                   sorted(set(cross_libs) - set(stage))))
        pending = targets.TARGETS["aarch64-linux"]["pending_sources"]
        require(not pending,
                "aarch64-linux still has pending_sources: "
                + ", ".join(pending))
        print("PASS discovery: the aarch64 stage list equals the target's "
              "%d lib_sources and no source is pending" % len(cross_libs))
        code, out = run(["ar", "t", archive])
        require(code == 0, "ar t failed:\n" + out)
        members = out.split()
        expected = [src.replace("/", "_") + ".o" for src in stage]
        require(members == expected,
                "the cross archive members %r, expected the stage list "
                "under flat unique names %r" % (members, expected))
        # The machine of every member is the ELF's numeric e_machine
        # (bytes 18-19 little-endian, as in case (c)), never readelf's
        # "Machine:" wording, which belongs to the binutils version:
        # the archive is unpacked and read byte by byte. readelf stays
        # in the failure text only.
        code, head_text = run(["readelf", "-h", archive])
        with tempfile.TemporaryDirectory(prefix="gs-cross-") as memdir:
            code, out = run(["ar", "x", archive], cwd=memdir)
            require(code == 0, "ar x failed:\n" + out)
            for member in members:
                path = os.path.join(memdir, member)
                require(os.path.isfile(path), "ar x left out " + member)
                found = elf_machine(elf_head(path))
                require(found == AARCH64_MACHINE,
                        "%s is e_machine 0x%x, target aarch64-linux is "
                        "0xb7; readelf -h said:\n%s"
                        % (member, found, head_text))
        print("PASS discovery: the cross archive holds the stage list "
              "under flat unique member names, every member e_machine 0xb7")

        # (k) Beside the archive: the target's crt0.o has the target's
        # numeric e_machine (the stub of task 4, the real startup later),
        # and libgs_c.sym is sorted, unique, and names the arch-neutral
        # symbols of the stage files.
        cross_crt0 = os.path.join(cross, "crt0.o")
        require(os.path.isfile(cross_crt0), "no cross crt0.o at " + cross_crt0)
        found = elf_machine(elf_head(cross_crt0))
        require(found == AARCH64_MACHINE,
                "the cross crt0.o is e_machine 0x%x, expected 0x%x"
                % (found, AARCH64_MACHINE))
        sym = os.path.join(cross, "libgs_c.sym")
        require(os.path.isfile(sym), "no cross manifest at " + sym)
        with open(sym, encoding="utf-8") as f:
            names = [line.strip() for line in f if line.strip()]
        require(names == sorted(set(names)),
                "the cross manifest is not sorted and unique")
        for name in ("memcpy", "qsort", "strlen"):
            require(name in names, "the cross manifest lacks " + name)
        print("PASS discovery: the cross crt0.o and manifest are built")
    except RuntimeError as e:
        return fail(str(e))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
