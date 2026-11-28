#!/usr/bin/env python3
"""Hermetic acceptance for the freestanding libgs_c profile.

Builds the goose applications with --freestanding, checks each artifact is a
static non-PIE executable with no system libraries, compares its defined
symbols against libgs_c.sym, runs it in a chroot with only the program, and
checks the stack-reserve behavior. It also drives run.py's --profile,
--compile-runtime and --math-accuracy modes (the latter against
mathcheck.py and the recorded ULP baseline), so one command covers the
whole freestanding profile; --docs --package stays a separate pre-merge
check. The gates accept only --exe build/goose: run.py drives them with
build/goose, and the math gate also depends on the default target's
libgs_c.a and crt0.o (test/freestanding/targets.py: libc_dir).
"""

import argparse
import os
import re
import shutil
import sys
import tempfile

import run as fixture_run
import targets

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.join(ROOT, "build")
RUN = os.path.join(HERE, "run.py")

FIXTURES = [
    "t_hello", "t_tls", "t_mem", "t_file", "t_stdio", "t_printf",
    "t_dir", "t_time", "t_signal", "t_thread", "t_sync", "t_stackattr",
    "t_math",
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
# group -> lines. The set of ok-lines printed in chroot must equal the
# union of these plus the final line.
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
}
POSIX_SELFTEST_FINAL = "ok posix selftest"


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def run(cmd, cwd=None, env=None, timeout=600):
    """fixture_run.run_cmd: a timeout raises RuntimeError, not
    TimeoutExpired, so the gates print FAIL instead of a traceback."""
    return fixture_run.run_cmd(cmd, timeout=timeout, cwd=cwd, env=env,
                               capture_output=True, text=True)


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

    # The dynamic-symbol table must not name glibc, and the entry must not
    # call into a libc start helper (a hidden static libc would still show
    # up as a call from _start's caller chain).
    # Static binaries are "not a dynamic object" for objdump (exit 1, empty
    # table), so only the table contents are asserted, not the exit code.
    proc = run(["objdump", "-T", path])
    require("GLIBC_" not in proc.stdout,
            "objdump -T names a glibc symbol:\n" + proc.stdout)
    proc = run(["objdump", "-d", path])
    require(proc.returncode == 0 and "__libc_start_main" not in proc.stdout,
            "disassembly references __libc_start_main")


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


def chroot_run(path, tmp):
    """Copy the binary into an empty root and run it there.

    GS_POSIX_MARKER rides in the environment: chroot keeps the caller's
    environment, sudo resets it, so the fallback re-plants the marker
    with sudo env.
    """
    root = os.path.join(tmp, "root")
    os.makedirs(root, exist_ok=True)
    name = os.path.basename(path)
    target = os.path.join(root, name)
    shutil.copy2(path, target)
    env = dict(os.environ)
    env["GS_POSIX_MARKER"] = "gs-posix"
    proc = run(["unshare", "-r", "-m", "-p", "-f", "chroot", root,
                "/" + name], env=env, timeout=60)
    if proc.returncode != 0 and ("Operation not permitted" in proc.stderr or
                                "unshare" in proc.stderr):
        proc = run(["sudo", "env", "GS_POSIX_MARKER=gs-posix", "chroot",
                    root, "/" + name], timeout=60)
    return proc


def check_chroot(path, expected, tmp):
    name = os.path.basename(path)
    proc = chroot_run(path, tmp)
    require(proc.returncode == 0, "%s in chroot exited %d:\n%s%s"
            % (name, proc.returncode, proc.stdout, proc.stderr))
    require(proc.stdout == expected, "%s chroot stdout %r != %r"
            % (name, proc.stdout, expected))


def check_posix_selftest(path, tmp):
    """Run posix_selftest in chroot and compare its ok-lines as a set.

    The comparison is symmetric: a missing symbol line and a stray or
    misspelled ok-line both fail, so the POSIX_SYMBOLS literal cannot
    drift from what the fixture actually prints. Exit 0 already proves
    no FAIL line was printed; the final line rides in the expected set.
    """
    proc = chroot_run(path, tmp)
    require(proc.returncode == 0,
            "posix_selftest in chroot exited %d:\n%s%s"
            % (proc.returncode, proc.stdout, proc.stderr))
    actual = {line for line in proc.stdout.splitlines()
              if line.startswith("ok ")}
    expected = set()
    for lines in POSIX_SYMBOLS.values():
        expected.update(lines)
    expected.add(POSIX_SELFTEST_FINAL)
    missing = sorted(expected - actual)
    extra = sorted(actual - expected)
    require(not missing,
            "posix_selftest missing ok-lines: " + ", ".join(missing))
    require(not extra,
            "posix_selftest unexpected ok-lines: " + ", ".join(extra))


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

    posix_selftest prints one ok-line per covered symbol and is compared
    against POSIX_SYMBOLS as a set; the other entries compare byte-exact
    against SELFTEST_OUTPUT. Both comparisons cover stdout and exit code.
    """
    for name in SELFTEST:
        exe = os.path.join(tmp, name)
        proc = run([sys.executable, RUN, "--fixture", name, "--exe", exe],
                   timeout=300)
        require(proc.returncode == 0, "%s failed:\n%s%s"
                % (name, proc.stdout, proc.stderr))
        if name == "posix_selftest":
            check_posix_selftest(exe, tmp)
        else:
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


def profile_check():
    """run.py --profile: the freestanding flags and every refusal."""
    proc = run([sys.executable, RUN, "--profile"], timeout=1200)
    require(proc.returncode == 0,
            "--profile failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")


def compile_runtime_check():
    """run.py --compile-runtime: the runtime compiles against our headers."""
    proc = run([sys.executable, RUN, "--compile-runtime"], timeout=1200)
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


def math_accuracy_check(tmp):
    """The math gate: run.py builds the three accuracy variants,
    mathcheck.py compares them with the recorded ULP baseline."""
    out = os.path.join(tmp, "math")
    proc = run([sys.executable, RUN, "--math-accuracy", "--out", out],
               timeout=1800)
    require(proc.returncode == 0,
            "--math-accuracy failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")
    proc = run([sys.executable, os.path.join(HERE, "mathcheck.py"),
                "--out", out, "--baseline",
                os.path.join(HERE, "math_ulp_baseline.txt"), "--check"],
               timeout=300)
    require(proc.returncode == 0,
            "math accuracy check failed:\n%s%s" % (proc.stdout, proc.stderr))
    print(proc.stdout, end="")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", default=os.path.join(BUILD, "goose"),
                        help="the goose compiler (default build/goose)")
    args = parser.parse_args(argv)
    try:
        require(os.path.abspath(args.exe) == os.path.join(BUILD, "goose"),
                "--exe must be build/goose for the freestanding gates; "
                "run.py drives the profile, runtime and math gates with "
                "build/goose, and the math gate also depends on the "
                "target's libgs_c.a and crt0.o under build/libgs_c/<target>")
        goose = os.path.abspath(args.exe)
        if not os.path.isfile(goose):
            return fail("missing compiler: " + goose)
        sym = os.path.join(targets.libc_dir(targets.default_target()),
                           "libgs_c.sym")
        if not os.path.isfile(sym):
            return fail("missing manifest: " + sym)
        uncovered = sorted(
            f[:-6] for f in os.listdir(HERE)
            if f.startswith("t_app_") and f.endswith(".goose")
            and f[:-6] not in APP_OUTPUT)
        require(not uncovered,
                "t_app_*.goose without a run.py GOOSE_EXPECTED entry: "
                + ", ".join(uncovered))
        profile_check()
        compile_runtime_check()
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
            mathcheck_selftest_check()
            math_accuracy_check(tmp)
        print("PASS freestanding acceptance")
        return 0
    except RuntimeError as e:
        return fail(str(e))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
