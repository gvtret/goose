#!/usr/bin/env python3
"""Check that the freestanding harness itself is target-aware.

Three cases, from the task 6 brief:

(a) elf_machine_ok(path, target) compares the target's numeric
    e_machine (bytes 18-19 little-endian), so an x86-64 ELF never
    satisfies aarch64-linux and a synthetic 0xb7 header never
    satisfies x86_64-linux; a file that is not an ELF at all
    satisfies nothing.

(b) check.py --target aarch64-linux run with the target's qemu
    removed from PATH prints FAIL and exits 1: a missing required
    tool is a failure, never a silent skip. The probe keeps every
    other tool the gate demands resolvable (symlinks without the
    qemu entry), so the FAIL it asks for is the qemu one.

(c) flags_for(target) composes the table's own program flags per
    target: x86_64-linux gets -fcf-protection=none and not
    -mno-outline-atomics, aarch64-linux the other way round, and
    run.py's build() really calls the helper instead of keeping a
    hardcoded list.

(d) check_strace reads the guest path out of qemu's argv, so the
    traced command must raise strace's default 32-byte string cut:
    a real cross-target run with a path longer than 32 bytes passes.
"""

import inspect
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

import check as acceptance  # noqa: E402  (for required_tools)
import run as fixture_run  # noqa: E402  (elf_machine_ok, flags_for)
import targets  # noqa: E402  (generated: TARGETS, default_target, libc_dir)

CHECK = os.path.join(HERE, "check.py")


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def case_elf_machine(tmp):
    """(a) The helper is numeric and cross-target: x86-64 != aarch64."""
    require(hasattr(fixture_run, "elf_machine_ok"),
            "run.py has no elf_machine_ok helper yet")
    x86_crt0 = os.path.join(targets.libc_dir("x86_64-linux"), "crt0.o")
    require(os.path.isfile(x86_crt0),
            "no x86_64-linux crt0.o at " + x86_crt0
            + "; build the library first (cmake -B build)")
    require(fixture_run.elf_machine_ok(x86_crt0, "x86_64-linux"),
            "the real x86-64 crt0.o does not satisfy its own target")
    require(not fixture_run.elf_machine_ok(x86_crt0, "aarch64-linux"),
            "elf_machine_ok accepted an x86-64 ELF for aarch64-linux")
    # The mirror on a synthetic header: e_machine 0xb7 in bytes 18-19,
    # little-endian, exactly the way the table says (never readelf text).
    head = bytearray(64)
    head[0:4] = b"\x7fELF"
    head[18] = 0xB7
    fake = os.path.join(tmp, "aarch64.o")
    with open(fake, "wb") as f:
        f.write(head)
    require(fixture_run.elf_machine_ok(fake, "aarch64-linux"),
            "the synthetic 0xb7 header does not satisfy aarch64-linux")
    require(not fixture_run.elf_machine_ok(fake, "x86_64-linux"),
            "the synthetic 0xb7 header was accepted for x86_64-linux")
    not_elf = os.path.join(tmp, "not-elf.bin")
    with open(not_elf, "wb") as f:
        f.write(b"not an ELF file at all, only text where a header sits")
    require(not fixture_run.elf_machine_ok(not_elf, "x86_64-linux"),
            "a non-ELF file satisfied a target")
    print("PASS harness: elf_machine_ok compares the numeric e_machine "
          "across both program targets")


def case_pe_machine(tmp):
    """(a2) The pe sentinel of the windows target: an MZ header with a
    PE signature naming the 0x8664 COFF machine satisfies
    x86_64-windows, an ELF never does, and a PE never satisfies an ELF
    target."""
    require(hasattr(fixture_run, "elf_machine_ok"),
            "run.py has no elf_machine_ok helper yet")
    win = targets.TARGETS.get("x86_64-windows")
    require(win is not None and win["elf_machine"] == "pe",
            "the table lost the x86_64-windows pe sentinel")
    mz = bytearray(0x80)
    mz[0:2] = b"MZ"
    mz[0x3c:0x40] = (0x40).to_bytes(4, "little")
    mz[0x40:0x44] = b"PE\x00\x00"
    mz[0x44:0x46] = (0x8664).to_bytes(2, "little")
    fake = os.path.join(tmp, "hello.exe")
    with open(fake, "wb") as f:
        f.write(mz)
    require(fixture_run.elf_machine_ok(fake, "x86_64-windows"),
            "the synthetic PE32+ header does not satisfy x86_64-windows")
    require(not fixture_run.elf_machine_ok(fake, "x86_64-linux"),
            "a PE image satisfied an ELF target")
    require(not fixture_run.elf_machine_ok(fake, "aarch64-linux"),
            "a PE image satisfied aarch64-linux")
    bad = os.path.join(tmp, "bad.exe")
    with open(bad, "wb") as f:
        f.write(mz[:0x44])  # MZ but no PE signature at e_lfanew
    require(not fixture_run.elf_machine_ok(bad, "x86_64-windows"),
            "an MZ file without a PE signature satisfied x86_64-windows")
    print("PASS harness: elf_machine_ok checks the PE32+ machine of "
          "x86_64-windows")


def case_qemu_required():
    """(b) check.py --target aarch64-linux without qemu: FAIL, exit 1."""
    require(hasattr(acceptance, "required_tools"),
            "check.py has no required_tools helper yet")
    spec = targets.TARGETS["aarch64-linux"]
    require(spec["qemu"], "the table lost aarch64-linux's qemu entry")
    with tempfile.TemporaryDirectory(prefix="gs-harness-") as tmp:
        for tool in acceptance.required_tools(spec):
            if tool == spec["qemu"]:
                continue  # the one tool the case removes from PATH
            path = shutil.which(tool)
            require(path is not None,
                    "the probe needs " + tool + " installed to prove the "
                    "qemu refusal (the case itself fails, it does not skip)")
            os.symlink(path, os.path.join(tmp, tool))
        env = dict(os.environ)
        env["PATH"] = tmp
        proc = subprocess.run([sys.executable, CHECK,
                               "--target", "aarch64-linux"],
                              cwd=HERE, env=env, capture_output=True,
                              text=True, timeout=120)
        out = proc.stdout + proc.stderr
        require(proc.returncode == 1,
                "check.py --target aarch64-linux without qemu exited %d, "
                "expected 1:\n%s" % (proc.returncode, out))
        require("FAIL" in out,
                "check.py --target aarch64-linux without qemu printed no "
                "FAIL line:\n" + out)
        require(spec["qemu"] in out,
                "the refusal does not name the missing qemu:\n" + out)
    print("PASS harness: a target without its qemu fails check.py, never "
          "skips")


def case_flags_for():
    """(c) flags_for composes each target's own program flags."""
    require(hasattr(fixture_run, "flags_for"),
            "run.py has no flags_for helper yet")
    x86_compile, x86_link = fixture_run.flags_for("x86_64-linux")
    a64_compile, a64_link = fixture_run.flags_for("aarch64-linux")
    x86_all = x86_compile + x86_link
    a64_all = a64_compile + a64_link
    require("-fcf-protection=none" in x86_all
            and "-mno-outline-atomics" not in x86_all,
            "x86_64-linux flags %r" % (x86_all,))
    require("-mno-outline-atomics" in a64_all
            and "-fcf-protection=none" not in a64_all,
            "aarch64-linux flags %r" % (a64_all,))
    for label, link in (("x86_64-linux", x86_link),
                        ("aarch64-linux", a64_link)):
        for flag in ("-nostdlib", "-static", "-no-pie", "-Wl,-e,_start"):
            require(flag in link,
                    "%s link flags lack %s: %r" % (label, flag, link))
    for label, compile_flags in (("x86_64-linux", x86_compile),
                                 ("aarch64-linux", a64_compile)):
        require("-std=c11" in compile_flags,
                "%s compile flags lack -std=c11: %r"
                % (label, compile_flags))
        # The harness builds programs: the table's program flags, without
        # the library build's warning set.
        require("-Wall" not in compile_flags,
                "%s compile flags carry the library warnings: %r"
                % (label, compile_flags))
    # The wiring, not only the helper: build() composes from flags_for.
    source = inspect.getsource(fixture_run.build)
    require("flags_for(" in source,
            "run.py build() does not take its flags from flags_for")
    print("PASS harness: flags_for returns each target's own program flags")


def case_strace_argv_full():
    """(d) check_strace must not lose the guest path to strace's cut.

    strace prints the execve filename whole but truncates every other
    string to 32 bytes without -s. A native run matches on the
    filename; a cross run names the program inside qemu's argv, so the
    full guest path only appears when the traced command raises the
    limit.

    The binary here is a two-instruction aarch64 stub, not the t_hello
    fixture: the case is about how check_strace parses qemu's argv, and
    the fixture only links once the port has its TLS and stdio tasks
    (the harness gate must not depend on how far the port has got). The
    stub is built with the same compiler and the same target flags the
    fixture link uses, so a change to either still reaches this case."""
    spec = targets.TARGETS["aarch64-linux"]
    with tempfile.TemporaryDirectory(prefix="gs-strace-cut-") as tmp:
        exe = os.path.join(tmp, "t_hello")
        require(len(exe) > 32,
                "the case needs a guest path past strace's 32-byte "
                "default cut, got: " + exe)
        src = os.path.join(tmp, "entry.S")
        with open(src, "w") as f:
            # exit_group(0): the program has to start, that is all. The
            # size and the stack note go in the same way the library's own
            # crt0.S writes them, so a stricter warning set cannot make
            # this stub and the real entry disagree.
            f.write("    .text\n"
                    "    .globl _start\n"
                    "    .type _start, @function\n"
                    "_start:\n"
                    "    mov x8, #94\n"
                    "    mov x0, #0\n"
                    "    svc #0\n"
                    "    .size _start, . - _start\n"
                    "    .section .note.GNU-stack,\"\",@progbits\n")
        compile_flags, link_flags = fixture_run.flags_for(spec["name"])
        cmd = ([fixture_run.cc_for(spec["name"])] + compile_flags +
               link_flags + [src, "-o", exe])
        proc = subprocess.run(cmd, cwd=HERE, capture_output=True,
                              text=True, timeout=600)
        require(proc.returncode == 0 and os.path.isfile(exe),
                " ".join(cmd) + " left no binary to trace:\n"
                + proc.stdout + proc.stderr)
        require(fixture_run.elf_machine_ok(exe, spec["name"]),
                "the stub is not an " + spec["name"] + " ELF:\n"
                + " ".join(cmd))
        acceptance.check_strace(exe, tmp, spec)
    print("PASS harness: check_strace matches the full guest path "
          "inside qemu's argv")


def main():
    try:
        with tempfile.TemporaryDirectory(prefix="gs-harness-") as tmp:
            case_elf_machine(tmp)
            case_pe_machine(tmp)
        case_flags_for()
        case_qemu_required()
        case_strace_argv_full()
        print("PASS harness target awareness: e_machine, flags_for, "
              "fail-not-skip, strace argv")
        return 0
    except RuntimeError as e:
        return fail(str(e))
    except subprocess.TimeoutExpired:
        return fail("check.py --target aarch64-linux hung without qemu")


if __name__ == "__main__":
    sys.exit(main())
