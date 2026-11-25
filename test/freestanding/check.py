#!/usr/bin/env python3
"""Hermetic acceptance for the freestanding libgs_c profile.

Builds the goose applications with --freestanding, checks each artifact is a
static non-PIE executable with no system libraries, compares its defined
symbols against libgs_c.sym, runs it in a chroot with only the program, and
checks the stack-reserve behavior.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.join(ROOT, "build")
RUN = os.path.join(HERE, "run.py")

FIXTURES = [
    "t_hello", "t_tls", "t_mem", "t_file", "t_stdio", "t_printf",
    "t_dir", "t_time", "t_signal", "t_thread", "t_sync", "t_stackattr",
    "t_math",
]
APPS = ["t_app_io", "t_app_threads", "t_app_math"]
APP_OUTPUT = {
    "t_app_io": "ok app-io\n",
    "t_app_threads": "ok app-threads\n",
    "t_app_math": "ok app-math\n",
}
# Fixtures proving libc semantics, run in chroot like the apps.
# Task 9 adds posix_selftest here.
SELFTEST = ["t_forexit"]
SELFTEST_OUTPUT = {
    "t_forexit": "",
}


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def run(cmd, cwd=None, env=None, timeout=600):
    return subprocess.run(cmd, cwd=cwd, env=env, capture_output=True,
                          text=True, timeout=timeout)


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def build_app(goose, tmp, stem, extra=()):
    env = dict(os.environ)
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    exe = os.path.join(tmp, stem)
    src = os.path.join(HERE, stem + ".goose")
    proc = run([goose, "build", "--freestanding", "-o", exe] +
               list(extra) + [src], cwd=tmp, env=env)
    require(proc.returncode == 0, "goose build %s failed:\n%s%s"
            % (stem, proc.stdout, proc.stderr))
    return exe


def readelf(path, option):
    proc = run(["readelf", option, "--wide", path])
    require(proc.returncode == 0, "readelf %s failed: %s"
            % (option, proc.stderr.strip()))
    return proc.stdout


def check_elf(path):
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


def defined_symbols(path):
    proc = run(["nm", "-g", "--defined-only", path])
    require(proc.returncode == 0, "nm --defined-only failed: " + proc.stderr)
    names = set()
    for line in proc.stdout.splitlines():
        fields = line.split()
        if len(fields) >= 3:
            names.add(fields[2])
    return names


def check_manifest(path, sym_path):
    with open(sym_path) as f:
        manifest = {line.strip() for line in f if line.strip()}
    extra = defined_symbols(path) - manifest
    allowed = {"_start", "main", "environ", "__bss_start", "__data_start",
               "_edata", "_end"}
    extra = {name for name in extra if name not in allowed
             and not name.startswith("gs_")
             and not name.endswith("_g")}
    require(not extra, "symbols not from libgs_c: " + ", ".join(sorted(extra)))


def check_markers(path):
    text = run(["nm", "-a", path]).stdout
    for marker in ("__libc_start_main", "__tls_get_addr", "_dl_", "GLIBC_"):
        require(marker not in text, "glibc marker in binary: " + marker)


def check_chroot(path, expected, tmp):
    root = os.path.join(tmp, "root")
    os.makedirs(root, exist_ok=True)
    name = os.path.basename(path)
    target = os.path.join(root, name)
    shutil.copy2(path, target)
    proc = run(["unshare", "-r", "-m", "-p", "-f", "chroot", root,
                "/" + name], timeout=60)
    if proc.returncode != 0 and ("Operation not permitted" in proc.stderr or
                                "unshare" in proc.stderr):
        proc = run(["sudo", "chroot", root, "/" + name], timeout=60)
    require(proc.returncode == 0, "%s in chroot exited %d:\n%s%s"
            % (name, proc.returncode, proc.stdout, proc.stderr))
    require(proc.stdout == expected, "%s chroot stdout %r != %r"
            % (name, proc.stdout, expected))


def check_strace(path, tmp):
    if not shutil.which("strace"):
        print("skip strace (not installed)")
        return
    proc = run(["strace", "-f", "-e", "trace=openat,execve", path],
               cwd=tmp, timeout=60)
    # strace -f prints a pid prefix only once it follows more than one
    # thread: "1234  ...", "[pid 1234] ...", or nothing for the traced root.
    # Our opens are openat(AT_FDCWD, "/lib/..."), which the old pattern
    # missed. The trace starts with the program's own execve, so all opens
    # after it belong to the program.
    bad = re.compile(r'openat\((?:AT_FDCWD,\s*)?"/(?:lib|usr/lib)')
    prog = os.path.realpath(path)
    started = False
    for line in (proc.stdout + proc.stderr).splitlines():
        rest = re.sub(r'^(?:\[pid\s+\d+\]|\d+)\s+', "", line)
        if rest.startswith("execve(") and prog in rest:
            started = True
            continue
        if started and bad.search(rest) and "= -1" not in rest:
            raise RuntimeError("program opened a system library: " + line)


def check_program(goose, path, expected, sym, tmp):
    check_elf(path)
    check_manifest(path, sym)
    check_markers(path)
    check_chroot(path, expected, tmp)
    check_strace(path, tmp)


def dry_run_check(goose, tmp):
    probe = os.path.join(tmp, "probe.goose")
    with open(probe, "w") as f:
        f.write("fn main() {}\n")
    env = dict(os.environ)
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    proc = run([goose, "build", "--freestanding", "--dry-run", probe],
               cwd=tmp, env=env)
    require(proc.returncode == 0, "dry-run failed:\n" + proc.stdout + proc.stderr)
    out = proc.stdout + proc.stderr
    for fragment in ("-nostdlib", "-static", "-no-pie", "_start",
                     "crt0.o", "libgs_c.a", "-ffunction-sections",
                     "-Wl,--gc-sections"):
        require(fragment in out, "dry-run lacks " + fragment)
    for lib in ("-lm", "-pthread", "-ldl"):
        require(lib not in out, "dry-run still links " + lib)


def fixtures_check():
    for fixture in FIXTURES:
        env = dict(os.environ)
        if fixture == "t_time":
            env["GS_TEST_ENV"] = "1"
        proc = run([sys.executable, RUN, "--fixture", fixture,
                    "--check-elf"], env=env, timeout=300)
        require(proc.returncode == 0, "%s failed:\n%s%s"
                % (fixture, proc.stdout, proc.stderr))


def selftest_check(tmp):
    """Build the SELFTEST fixtures via run.py --exe and run them in chroot.

    The byte-exact check_chroot comparison covers both requirements: the
    expected stdout (empty for t_forexit) and exit code 0.
    """
    for name in SELFTEST:
        exe = os.path.join(tmp, name)
        proc = run([sys.executable, RUN, "--fixture", name, "--exe", exe],
                   timeout=300)
        require(proc.returncode == 0, "%s failed:\n%s%s"
                % (name, proc.stdout, proc.stderr))
        check_chroot(exe, SELFTEST_OUTPUT[name], tmp)
        print("PASS %s (chroot)" % name)


def stack_reserve_check(goose, tmp):
    src = os.path.join(HERE, "t_stack_reserve.goose")
    default = build_app(goose, tmp, "t_stack_reserve")
    proc = run(["bash", "-c", 'ulimit -v 262144; exec "$1"', "--", default],
               cwd=tmp, timeout=60)
    require(proc.returncode == 0 and proc.stdout.strip() == "3",
            "default stack reserve under ulimit failed:\n%s%s"
            % (proc.stdout, proc.stderr))

    small = os.path.join(tmp, "t_stack_reserve_64k")
    env = dict(os.environ)
    env["GOOSE_HOME"] = os.path.join(tmp, "home")
    proc = run([goose, "build", "--freestanding", "--stack-reserve", "64K",
                "-o", small, src], cwd=tmp, env=env)
    require(proc.returncode == 0, "64K build failed:\n" + proc.stdout + proc.stderr)
    proc = run(["bash", "-c", 'ulimit -v 262144; exec "$1"', "--", small],
               cwd=tmp, timeout=60)
    require(proc.returncode == 1 and
            "data stack overflow" in proc.stderr and
            "64 KB" in proc.stderr,
            "64K overflow not reported:\n%s%s" % (proc.stdout, proc.stderr))

    proc = run([goose, "build", "--freestanding", "--stack-reserve", "300T",
                src], cwd=tmp, env=env)
    require(proc.returncode == 1 and "300T" in proc.stderr,
            "300T was not rejected:\n" + proc.stdout + proc.stderr)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=os.path.join(BUILD, "goose"),
                        help="the goose compiler (default build/goose)")
    args = parser.parse_args(argv)
    goose = os.path.abspath(args.exe)
    if not os.path.isfile(goose):
        return fail("missing compiler: " + goose)
    build = os.path.dirname(goose)
    sym = os.path.join(build, "libgs_c.sym")
    if not os.path.isfile(sym):
        return fail("missing manifest: " + sym)
    try:
        fixtures_check()
        with tempfile.TemporaryDirectory(prefix="gs-check-") as tmp:
            dry_run_check(goose, tmp)
            for stem in APPS:
                path = build_app(goose, tmp, stem)
                check_program(goose, path, APP_OUTPUT[stem], sym, tmp)
                print("PASS " + stem)
            stack_reserve_check(goose, tmp)
            print("PASS stack reserve")
            selftest_check(tmp)
        print("PASS freestanding acceptance")
        return 0
    except RuntimeError as e:
        return fail(str(e))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
