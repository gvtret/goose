#!/usr/bin/env python3
"""Boundary self-test for the mathcheck.py comparator and its case counts.

The boundary checks feed mathcheck.compare directly with state tuples
((class, sign, Fraction) or ("inf", sign, None) and friends).  The
emitter cannot produce a hi/lo pair for the exact band endpoint
max + ulp/2 (it rounds that to inf), and 2^-1075 is not representable
as a double at all; state tuples sidestep both limits and test the
rules themselves.

The counts probes drive mathcheck.py --check over synthetic outputs and
require the exit code the gate contract promises: a missing
counts file (case_counts_path names it after the baseline), a
REQUIRED function with no measured case, a
counts line removed from the file, and a measured count below the
recorded one must all fail; growth is a corpus extension and passes.
"""

import os
import struct
import subprocess
import sys
import tempfile
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from mathcheck import (DBL_MAX, DBL_MIN_SUB, FLT_MAX, FLT_MIN_SUB,
                       REQUIRED, case_counts_path, compare, ulp_step)

MATHCHECK = os.path.join(HERE, "mathcheck.py")
failures = []


def check(name, ok, detail=""):
    if ok:
        print("PASS " + name)
    else:
        print("FAIL %s%s" % (name, ": " + detail if detail else ""))
        failures.append(name)


def expect(name, ours, reference, width, problem_expected, ulp_expected=None):
    """One compare() call: the problem must match the expectation, and
    when no problem is expected the ULP value must match too."""
    ulp, problem = compare(ours, reference, width, limit=None)
    if problem_expected:
        check(name, problem is not None,
              "expected a problem, got ulp=%s problem=%r" % (ulp, problem))
    else:
        ok = problem is None and (ulp_expected is None
                                  or ulp == ulp_expected)
        check(name, ok, "ulp=%s problem=%r" % (ulp, problem))


def state(value, sign=1, width=64):
    """A finite state tuple for a value on the given grid."""
    minimum = FLT_MIN_SUB if width == 32 else DBL_MIN_SUB
    kind = "subnormal" if abs(value) < minimum else "normal"
    return (kind, sign, Fraction(value))


def boundary_checks():
    """The overflow band, underflow floor and class/sign rules, on both
    grids."""
    for width in (64, 32):
        maximum = DBL_MAX if width == 64 else FLT_MAX
        minimum = DBL_MIN_SUB if width == 64 else FLT_MIN_SUB
        tag = str(width)
        step = ulp_step(maximum, width)

        # ref == max: only the maximum itself is correct.
        expect("at-max/" + tag, state(maximum, width=width),
               state(maximum, width=width), width, problem_expected=False,
               ulp_expected=Fraction(0))
        expect("at-max-inf/" + tag, ("inf", 1, None),
               state(maximum, width=width), width, problem_expected=True)

        # ref in (max, max + step/2]: max and inf are both correct.
        half = step / 2
        band_ref = ("normal", 1, Fraction(maximum) + half)
        expect("band-max/" + tag, state(maximum, width=width),
               band_ref, width, problem_expected=False,
               ulp_expected=Fraction(0))
        expect("band-inf/" + tag, ("inf", 1, None),
               band_ref, width, problem_expected=False,
               ulp_expected=Fraction(0))

        # ref past max + step/2: inf is the only correct rounding.
        past_ref = ("normal", 1, Fraction(maximum) + half + step / 4)
        expect("past-band-inf/" + tag, ("inf", 1, None),
               past_ref, width, problem_expected=False,
               ulp_expected=Fraction(0))
        expect("past-band-max/" + tag, state(maximum, width=width),
               past_ref, width, problem_expected=True)

        # ref below the smallest subnormal: 0 or that subnormal, with
        # the reference's sign; anything else fails.
        under_ref = ("normal", 1, minimum / 2)
        expect("underflow-zero/" + tag, ("zero", 1, Fraction(0)),
               under_ref, width, problem_expected=False,
               ulp_expected=Fraction(0))
        expect("underflow-min/" + tag, ("subnormal", 1, minimum),
               under_ref, width, problem_expected=False,
               ulp_expected=Fraction(0))
        expect("underflow-two-min/" + tag, ("subnormal", 1, minimum * 2),
               under_ref, width, problem_expected=True)
        expect("underflow-sign/" + tag, ("subnormal", -1, minimum),
               under_ref, width, problem_expected=True)
        expect("underflow-zero-sign/" + tag, ("zero", -1, Fraction(0)),
               under_ref, width, problem_expected=True)

        # ref == the smallest subnormal: the common branch, where
        # rounding to 0 is exactly one step away.
        min_ref = ("normal", 1, minimum)
        expect("min-boundary-zero/" + tag, ("zero", 1, Fraction(0)),
               min_ref, width, problem_expected=False,
               ulp_expected=Fraction(1))
        expect("min-boundary-min/" + tag, ("subnormal", 1, minimum),
               min_ref, width, problem_expected=False,
               ulp_expected=Fraction(0))

    # Class and sign rules: NaN ignores sign and payload; inf and zero
    # compare by sign.
    expect("nan-class", ("nan", -1, None), ("nan", 1, None), 64,
           problem_expected=False, ulp_expected=Fraction(0))
    expect("nan-vs-value", state(Fraction(1)), ("nan", 1, None), 64,
           problem_expected=True)
    expect("inf-sign", ("inf", 1, None), ("inf", 1, None), 64,
           problem_expected=False, ulp_expected=Fraction(0))
    expect("inf-wrong-sign", ("inf", -1, None), ("inf", 1, None), 64,
           problem_expected=True)
    expect("zero-sign", ("zero", 1, Fraction(0)),
           ("zero", 1, Fraction(0)), 64, problem_expected=False,
           ulp_expected=Fraction(0))
    expect("zero-wrong-sign", ("zero", -1, Fraction(0)),
           ("zero", 1, Fraction(0)), 64, problem_expected=True)


# Two exactly representable values per case pair; the same value feeds
# the float result, the double result and the hi/lo oracle pair, so
# every synthetic case measures 0 ULP.
CASE_VALUES = (Fraction(1, 2), Fraction(1))


def synthetic_outputs(directory):
    """One passing case pair per REQUIRED function, in all three
    variants."""
    freestanding, hosted, oracle = [], [], []
    for name in sorted(REQUIRED):
        width = 32 if name.endswith("f") else 64
        c_type = "<f" if width == 32 else "<d"
        i_type = "<I" if width == 32 else "<Q"
        for case, value in zip(("c1", "c2"), CASE_VALUES):
            result = struct.unpack(i_type, struct.pack(c_type,
                                                       float(value)))[0]
            hi = struct.unpack("<Q", struct.pack("<d", float(value)))[0]
            line = "%s %s" % (name, case)
            freestanding.append("%s %x" % (line, result))
            hosted.append("%s %x" % (line, result))
            oracle.append("%s %016x 0000000000000000" % (line, hi))
    for filename, lines in (("freestanding.txt", freestanding),
                            ("hosted.txt", hosted),
                            ("longdouble.txt", oracle)):
        with open(os.path.join(directory, filename), "w") as stream:
            stream.write("\n".join(lines) + "\n")


def synthetic_baseline(directory):
    path = os.path.join(directory, "baseline.txt")
    with open(path, "w") as stream:
        stream.write("# synthetic baseline for the mathcheck self-test\n")
        for name in sorted(REQUIRED):
            stream.write("%s 0.50\n" % name)
    return path


def write_counts(path, count):
    with open(path, "w") as stream:
        for name in sorted(REQUIRED):
            stream.write("%s %d\n" % (name, count))


def run_check(out, baseline):
    """Run --check; a hang is a self-test FAIL, not a traceback."""
    try:
        return subprocess.run(
            [sys.executable, MATHCHECK, "--out", out,
             "--baseline", baseline, "--check"],
            capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired as exc:
        text = exc.stdout or ""
        if isinstance(text, bytes):
            text = text.decode("utf-8", "replace")
        return subprocess.CompletedProcess(
            [], 124, text + "\nmathcheck --check timed out after 60 s", "")


def counts_probes():
    """--check must accept growth and refuse a missing counts file, a
    pruned REQUIRED function, a missing counts line and a measured
    count below the recorded corpus."""
    with tempfile.TemporaryDirectory(prefix="gs-mathself-") as tmp:
        outputs = os.path.join(tmp, "out")
        os.makedirs(outputs)
        synthetic_outputs(outputs)
        baseline = synthetic_baseline(tmp)
        # The counts file is named after the baseline by mathcheck's own
        # rule (case_counts_path), so the self-test tracks the derivation
        # instead of hardcoding a name.
        counts = case_counts_path(baseline)

        # (a) growth passes: every function is measured twice and
        # recorded once, a corpus extension the gate must accept.
        write_counts(counts, 1)
        proc = run_check(outputs, baseline)
        check("count-growth", proc.returncode == 0 and
              "PASS case counts" in proc.stdout,
              "exit %d, expected 0: %s" % (proc.returncode,
                                           proc.stderr.strip()))

        # (b) the exact recorded count also passes.
        write_counts(counts, 2)
        proc = run_check(outputs, baseline)
        check("count-exact", proc.returncode == 0 and
              "PASS case counts" in proc.stdout,
              "exit %d, expected 0: %s" % (proc.returncode,
                                           proc.stderr.strip()))

        # (c) no counts file next to the baseline: --check
        # refuses to pass a gate it cannot fully evaluate.
        os.remove(counts)
        proc = run_check(outputs, baseline)
        check("counts-file-missing", proc.returncode == 1 and
              "missing case counts" in proc.stderr,
              "exit %d, expected 1: %s" % (proc.returncode,
                                           proc.stderr.strip()))

        # (d) every line of one REQUIRED function removed from the
        # outputs: the counts gate must see no measured case for it.
        write_counts(counts, 2)
        pruned = os.path.join(tmp, "pruned")
        os.makedirs(pruned)
        for filename in ("freestanding.txt", "hosted.txt",
                         "longdouble.txt"):
            with open(os.path.join(outputs, filename)) as stream:
                lines = [line for line in stream
                         if not line.startswith("sin ")]
            with open(os.path.join(pruned, filename), "w") as stream:
                stream.writelines(lines)
        proc = run_check(pruned, baseline)
        check("required-function-pruned", proc.returncode == 1 and
              "case counts failed" in proc.stderr and
              "no measured cases" in proc.stderr,
              "exit %d, expected 1: %s" % (proc.returncode,
                                           proc.stderr.strip()))

        # (e) one counts line removed: --check refuses an incomplete
        # counts file, so an unrelated failure cannot stand in for it.
        write_counts(counts, 2)
        with open(counts) as stream:
            lines = [line for line in stream
                     if not line.startswith("sin ")]
        with open(counts, "w") as stream:
            stream.writelines(lines)
        proc = run_check(outputs, baseline)
        check("counts-line-missing", proc.returncode == 1 and
              "case counts failed" in proc.stderr and
              "no recorded case count" in proc.stderr,
              "exit %d, expected 1: %s" % (proc.returncode,
                                           proc.stderr.strip()))

        # (f) a recorded count above the measured corpus: --check
        # refuses, the corpus cannot shrink below what was recorded.
        write_counts(counts, 3)
        proc = run_check(outputs, baseline)
        check("count-below-recorded", proc.returncode == 1 and
              "case counts failed" in proc.stderr and
              "below the recorded" in proc.stderr,
              "exit %d, expected 1: %s" % (proc.returncode,
                                           proc.stderr.strip()))


def main():
    boundary_checks()
    counts_probes()
    if failures:
        print("FAIL mathcheck self-test: %s" % ", ".join(failures))
        return 1
    print("PASS mathcheck self-test")
    return 0


if __name__ == "__main__":
    sys.exit(main())
