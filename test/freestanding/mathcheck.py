#!/usr/bin/env python3
"""ULP comparator for the math accuracy corpus.

`run.py --math-accuracy --out DIR` writes three files:

  DIR/freestanding.txt  libgs_c results, linked without the system libc
  DIR/hosted.txt        glibc results, the regression signal
  DIR/longdouble.txt    the matching <function>l reference (atan2l for
                        atan2), printed as hi/lo double bits

The metric and the thresholds follow
docs/design/freestanding_libgs_c_s3_remainder.md: the step is
2^(floor(log2|ref|) - 52), clamped below at 2^-1074 (-23 / 2^-149 for
float), and the error is |ours - ref| / step with ref taken as the exact
rational value hi + lo.  Cases are keyed by (function, case name) only;
the binary atan2/atan2f cases therefore need no extra plumbing here, and
the long double oracle is the matching <function>l (atan2l for atan2).
The hi/lo pair carries the 64-bit mantissa of the long double result, so
below 2^-1074 (2^-149 for float) hi + lo collapses onto the target grid
and the oracle cannot resolve smaller steps; such cases pass only
through the class and sign comparison of the underflow path.

For width 64 no corpus case falls in the overflow band (max, max +
ulp/2]: the emitter rounds the long double reference to nearest, so
an interior band point prints hi=DBL_MAX with a finite positive lo
and does reach compare, and only the exact endpoint max + ulp/2
rounds up to an inf reference (hi=inf with an unusable lo).  Only the
float grid represents the band exactly, and the self-test probes the
rule synthetically on both 64- and 32-bit grids.  --target chooses
which target's baseline to use (the table's default keeps
math_ulp_baseline.txt, another target gets its own
math_ulp_baseline_<target>.txt beside it; --baseline overrides the
choice explicitly).  --record writes the per-function maxima of the
freestanding results into the baseline and the per-function case
counts next to it; --check enforces measured
<= baseline, requires a baseline entry for every measured function
and a case count not below the recorded one, keeps the glibc signal
within 4 ULP, and compares class and sign for inf, NaN and zeros
instead of bits.
"""

import argparse
import os
import struct
import sys
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import targets  # generated: TARGETS, default_target

DBL_MIN_SUB = Fraction(1, 1 << 1074)
DBL_MIN_NORMAL = Fraction(1, 1 << 1022)
DBL_MAX = (2 - Fraction(1, 1 << 52)) * (1 << 1023)
FLT_MIN_SUB = Fraction(1, 1 << 149)
FLT_MIN_NORMAL = Fraction(1, 1 << 126)
FLT_MAX = (2 - Fraction(1, 1 << 23)) * (1 << 127)

# The documented tolerance per function; tanh is the one exception.
LIMITS = {"tanh": Fraction(3), "tanhf": Fraction(3)}
SIGNAL_LIMIT = Fraction(4)

# The whole v1 math surface. A missing function means the corpus or the
# harness shrank without a decision, so both --record and --check refuse
# a result that does not measure every one of them with at least one case.
REQUIRED = frozenset([
    "sin", "sinf", "cos", "cosf", "tan", "tanf",
    "asin", "asinf", "acos", "acosf", "atan", "atanf", "atan2", "atan2f",
    "exp", "expf", "exp2", "exp2f", "expm1", "expm1f",
    "log", "logf", "log2", "log2f", "log10", "log10f", "log1p", "log1pf",
    "pow", "powf", "hypot", "hypotf", "cbrt", "cbrtf",
    "sinh", "sinhf", "cosh", "coshf", "tanh", "tanhf",
])


def require_functions(names, source):
    """Fail when a required function has no measured case or no entry."""
    missing = sorted(REQUIRED - set(names))
    if missing:
        raise RuntimeError("%s lacks required functions: %s"
                           % (source, ", ".join(missing)))


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    return 1


def is_float(name):
    return name.endswith("f")


def width_of(name):
    return 32 if is_float(name) else 64


def parse_output(path):
    """Read "<name> <case> <bits>" or "<name> <case> <hi> <lo>" lines."""
    entries = {}
    if not os.path.exists(path):
        raise RuntimeError("missing output: " + path)
    with open(path) as stream:
        for number, line in enumerate(stream, 1):
            fields = line.split()
            if not fields:
                continue
            if len(fields) == 3:
                name, case, first = fields
                second = None
            elif len(fields) == 4:
                name, case, first, second = fields
            else:
                raise RuntimeError("%s:%d: expected 3 or 4 fields, got %r"
                                   % (path, number, line.strip()))
            try:
                high = int(first, 16)
                low = None if second is None else int(second, 16)
            except ValueError:
                raise RuntimeError("%s:%d: not hexadecimal: %r"
                                   % (path, number, line.strip()))
            key = (name, case)
            if key in entries:
                raise RuntimeError("%s:%d: duplicate case %s %s"
                                   % (path, number, name, case))
            entries[key] = (high, low)
    if not entries:
        raise RuntimeError("no cases in " + path)
    return entries


def decode(bits, width):
    """Return (class, sign, exact value or None) for a result in bits."""
    if bits < 0 or bits >= 1 << width:
        raise RuntimeError("%d-bit value out of range: %x" % (width, bits))
    if width == 32:
        sign_bit = 1 << 31
        exponent = (bits >> 23) & 0xff
        fraction = bits & 0x7fffff
        exponent_mask = 0xff
    else:
        sign_bit, exponent = 1 << 63, (bits >> 52) & 0x7ff
        fraction = bits & ((1 << 52) - 1)
        exponent_mask = 0x7ff
    sign = -1 if bits & sign_bit else 1
    if exponent == exponent_mask:
        return ("nan" if fraction else "inf"), sign, None
    if exponent == 0 and fraction == 0:
        return "zero", sign, Fraction(0)
    kind = "float" if width == 32 else "double"
    pattern = "<I" if width == 32 else "<Q"
    raw = struct.unpack("<f" if width == 32 else "<d",
                        struct.pack(pattern, bits))[0]
    # Fraction(float) is exact; the type check keeps the width honest.
    if raw != raw or raw in (float("inf"), float("-inf")):
        raise RuntimeError("unexpected %s bits %x" % (kind, bits))
    return ("subnormal" if exponent == 0 else "normal"), sign, Fraction(raw)


def reference_entry(high, low, width):
    """The long double reference, hi + lo, classified on the target grid."""
    high_class, high_sign, high_value = decode(high, 64)
    if high_class == "nan":
        return "nan", high_sign, None
    if high_class == "inf":
        return "inf", high_sign, None
    if low is None:
        raise RuntimeError("a single 64-bit value is not a reference pair")
    low_class, _, low_value = decode(low, 64)
    if low_class in ("nan", "inf"):
        raise RuntimeError("unusable reference: hi=%016x lo=%016x"
                           % (high, low))
    value = high_value + low_value
    if value == 0:
        return "zero", high_sign, Fraction(0)
    sign = 1 if value > 0 else -1
    normal = FLT_MIN_NORMAL if width == 32 else DBL_MIN_NORMAL
    kind = "subnormal" if abs(value) < normal else "normal"
    return kind, sign, value


def floor_log2(value):
    """floor(log2(value)) for a positive Fraction, computed exactly."""
    numerator, denominator = value.numerator, value.denominator
    exponent = numerator.bit_length() - denominator.bit_length()
    if exponent >= 0:
        if numerator < denominator << exponent:
            exponent -= 1
    elif numerator << -exponent < denominator:
        exponent -= 1
    return exponent


def ulp_step(magnitude, width):
    minimum = FLT_MIN_SUB if width == 32 else DBL_MIN_SUB
    if magnitude == 0:
        return minimum
    shift = 23 if width == 32 else 52
    step = Fraction(2) ** (floor_log2(magnitude) - shift)
    return step if step > minimum else minimum


def compare(ours, reference, width, limit):
    """Return (ulp, problem); a problem is a class or sign mismatch."""
    if reference[0] == "nan":
        if ours[0] != "nan":
            return None, "expected NaN, got " + ours[0]
        return Fraction(0), None
    if reference[0] == "inf":
        if ours[0] != "inf":
            return None, "expected inf, got " + ours[0]
        if ours[1] != reference[1]:
            return None, "inf sign differs"
        return Fraction(0), None
    if reference[0] == "zero":
        if ours[0] != "zero":
            return None, "expected zero, got " + ours[0]
        if ours[1] != reference[1]:
            return None, "zero sign differs"
        return Fraction(0), None
    # Overflow: past max + half a step inf is the only correct rounding;
    # between max and max + half a step either rounding is legitimate.
    # Underflow: below the minimum subnormal only 0 or that subnormal
    # (with the reference's sign) is a correct rounding.
    maximum = FLT_MAX if width == 32 else DBL_MAX
    minimum = FLT_MIN_SUB if width == 32 else DBL_MIN_SUB
    magnitude = abs(reference[2])
    if magnitude > maximum + ulp_step(maximum, width) / 2:
        if ours[0] != "inf":
            return None, "expected inf, got " + ours[0]
        if ours[1] != reference[1]:
            return None, "inf sign differs"
        return Fraction(0), None
    if magnitude > maximum:
        if ours[0] == "inf":
            if ours[1] != reference[1]:
                return None, "inf sign differs"
            return Fraction(0), None
        if ours[0] != "normal" or ours[1] != reference[1] or abs(ours[2]) != maximum:
            return None, "expected the width's maximum or inf, got " + ours[0]
        return Fraction(0), None
    if magnitude < minimum:
        if ours[0] == "zero":
            if ours[1] != reference[1]:
                return None, "zero sign differs"
            return Fraction(0), None
        if ours[0] == "subnormal" and ours[1] == reference[1] \
                and abs(ours[2]) == minimum:
            return Fraction(0), None
        return None, "expected 0 or the minimum subnormal, got " + ours[0]
    if ours[0] in ("inf", "nan"):
        return None, "expected a finite value, got " + ours[0]
    if ours[1] != reference[1]:
        return None, "sign differs"
    step = ulp_step(abs(reference[2]), width)
    ulp = abs(ours[2] - reference[2]) / step
    if limit is not None and ulp > limit:
        return ulp, "exceeds %s ULP" % limit
    return ulp, None


def read_baseline(path):
    """Return ({name: Fraction max}, [comment lines], [name order])."""
    maxima, comments, order = {}, [], []
    if not os.path.exists(path):
        raise RuntimeError("missing baseline: " + path)
    with open(path) as stream:
        for number, line in enumerate(stream, 1):
            text = line.strip()
            if not text:
                continue
            if text.startswith("#"):
                comments.append(line.rstrip("\n"))
                continue
            fields = text.split()
            if len(fields) != 2:
                raise RuntimeError("%s:%d: expected '<function> <max ULP>'"
                                   % (path, number))
            name = fields[0]
            if name in maxima:
                raise RuntimeError("%s:%d: duplicate baseline entry %s"
                                   % (path, number, name))
            try:
                maxima[name] = Fraction(fields[1])
            except (ValueError, ZeroDivisionError):
                raise RuntimeError("%s:%d: not a number: %r"
                                   % (path, number, fields[1]))
            order.append(name)
    return maxima, comments, order


def baseline_bound(value):
    """Upper bound of an ULP maximum, rounded up to 0.01."""
    hundredths = ((value.numerator * 100 + value.denominator - 1)
                  // value.denominator)
    return "%d.%02d" % (hundredths // 100, hundredths % 100)


def record(path, measured):
    old, comments, order = read_baseline(path)
    for name in measured:
        if name not in order:
            order.append(name)
    with open(path, "w") as stream:
        for line in comments:
            stream.write(line + "\n")
        for name in sorted(order):
            text = (baseline_bound(measured[name]) if name in measured
                    else baseline_bound(old[name]))
            stream.write("%s %s\n" % (name, text))
    for name in sorted(measured):
        print("%s %.3f ULP" % (name, float(measured[name])))


def measure(results, references, limit):
    """Return ({name: max ULP}, {name: case count}, [problems]).

    The counts are collected separately from the maxima: every case of
    a function in results counts, problems or not, so --check can
    refuse a corpus that shrank below what was recorded.
    """
    measured, counts, problems = {}, {}, []
    for key in sorted(results):
        name, case = key
        counts[name] = counts.get(name, 0) + 1
        if key not in references:
            problems.append("%s %s: no reference case" % key)
            continue
        reference, width = references[key]
        ours = decode(results[key][0], width)
        ulp, problem = compare(ours, reference, width, limit)
        if problem:
            problems.append("%s %s: %s" % (name, case, problem))
            continue
        # A function whose corpus maximum is 0 ULP still needs its
        # baseline entry and PASS line, so the first case always records.
        if name not in measured or ulp > measured[name]:
            measured[name] = ulp
    return measured, counts, problems


def baseline_for(target):
    """The ULP baseline file of a target. The table's default target
    keeps the original, unsuffixed name; every other target gets its
    own file next to it, so recording a cross baseline cannot touch
    the recorded x86-64 numbers. An unknown name needs no special
    case: its file simply does not exist yet, and reading it fails."""
    if target == targets.default_target():
        return os.path.join(HERE, "math_ulp_baseline.txt")
    return os.path.join(HERE, "math_ulp_baseline_" + target + ".txt")


def case_counts_path(baseline_path):
    """The counts file lives next to the baseline it was recorded with
    and is named after that baseline: math_ulp_baseline*.txt pairs with
    math_case_counts*.txt, so per-target files stay apart without a
    registry. A baseline spelled by hand gets its own .counts.txt."""
    stem = os.path.basename(baseline_path)
    if stem.startswith("math_ulp_baseline"):
        stem = "math_case_counts" + stem[len("math_ulp_baseline"):]
    else:
        stem += ".counts.txt"
    return os.path.join(os.path.dirname(baseline_path), stem)


def write_case_counts(path, counts):
    with open(path, "w") as stream:
        for name in sorted(counts):
            stream.write("%s %d\n" % (name, counts[name]))


def check_case_counts(counts, path):
    """The corpus cannot shrink below what was recorded: a missing counts
    file, a required function without a line and a measured count below
    the recorded one all fail; growth is a corpus extension and passes."""
    if not os.path.exists(path):
        raise RuntimeError("missing case counts: " + path)
    recorded = {}
    with open(path) as stream:
        for number, line in enumerate(stream, 1):
            text = line.strip()
            if not text:
                continue
            fields = text.split()
            if len(fields) != 2 or not fields[1].isdigit():
                raise RuntimeError("%s:%d: expected '<function> <count>'"
                                   % (path, number))
            if fields[0] in recorded:
                raise RuntimeError("%s:%d: duplicate case count %s"
                                   % (path, number, fields[0]))
            recorded[fields[0]] = int(fields[1])
    problems = []
    for name in sorted(REQUIRED):
        if name not in counts:
            problems.append("%s: no measured cases" % name)
        elif name not in recorded:
            problems.append("%s: no recorded case count" % name)
        elif counts[name] < recorded[name]:
            problems.append("%s: %d cases, below the recorded %d"
                            % (name, counts[name], recorded[name]))
    if problems:
        raise RuntimeError("case counts failed:\n  " + "\n  ".join(problems))
    print("PASS case counts: %d cases across %d functions"
          % (sum(counts.values()), len(counts)))


def check(out, baseline_path):
    freestanding = parse_output(os.path.join(out, "freestanding.txt"))
    hosted = parse_output(os.path.join(out, "hosted.txt"))
    oracle = parse_output(os.path.join(out, "longdouble.txt"))

    if set(freestanding) != set(oracle) or set(hosted) != set(oracle):
        parts = []
        for label, values in (("freestanding", freestanding),
                              ("hosted", hosted)):
            absent = sorted(set(oracle) - set(values))[:3]
            extra = sorted(set(values) - set(oracle))[:3]
            if absent:
                parts.append("%s lacks %s" % (label, ", ".join(
                    "%s %s" % key for key in absent)))
            if extra:
                parts.append("%s has extra %s" % (label, ", ".join(
                    "%s %s" % key for key in extra)))
        raise RuntimeError("the three variants disagree on the corpus: "
                           + "; ".join(parts))

    # The freestanding and hosted variants print one field per case; a
    # hi/lo pair belongs to the long double reference only.
    for label, entries in (("freestanding", freestanding),
                           ("hosted", hosted)):
        paired = sorted(key for key, (_, low) in entries.items()
                        if low is not None)[:1]
        if paired:
            raise RuntimeError("%s.txt prints a hi/lo pair for %s %s"
                               % (label, paired[0][0], paired[0][1]))

    # Build with the width from the function name; a single 64-bit field
    # means the long double variant did not run.
    references = {}
    for key, (high, low) in oracle.items():
        if low is None:
            raise RuntimeError("longdouble.txt has no hi/lo pair for %s %s"
                               % key)
        references[key] = (reference_entry(high, low, width_of(key[0])),
                           width_of(key[0]))

    baseline, _, _ = read_baseline(baseline_path)
    measured, counts, problems = measure(freestanding, references,
                                         limit=None)
    # The counts gate runs first so its "no measured cases" branch owns
    # the pruned-REQUIRED failure; require_functions still refuses a
    # missing function on the record path and in the baseline.
    check_case_counts(counts, case_counts_path(baseline_path))
    require_functions(measured, "measured output")
    require_functions(baseline, "baseline")
    for name, value in measured.items():
        limit = LIMITS.get(name, Fraction(2))
        if value > limit:
            problems.append("%s: %.3f ULP exceeds the %s ULP limit"
                            % (name, float(value), limit))
        if name not in baseline:
            problems.append("%s: no baseline entry" % name)
        elif value > baseline[name]:
            problems.append("%s: %.3f ULP exceeds the baseline %.3f"
                            % (name, float(value), float(baseline[name])))
    if problems:
        raise RuntimeError("accuracy check failed:\n  " + "\n  ".join(problems))

    for name in sorted(measured):
        print("PASS %s: max %.3f ULP (baseline %.3f)"
              % (name, float(measured[name]), float(baseline[name])))

    # The glibc signal: a second implementation may disagree by a few ULP,
    # anything beyond 4 ULP is reported even if the reference check passed.
    signals, _, problems = measure(hosted, references, limit=SIGNAL_LIMIT)
    if problems:
        raise RuntimeError("glibc signal failed:\n  " + "\n  ".join(problems))
    for name in sorted(signals):
        print("PASS signal %s: glibc within %.3f ULP of the reference"
              % (name, float(signals[name])))
    print("PASS classes and signs: inf, NaN and zeros compare by class "
          "and sign")
    print("PASS math accuracy")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True,
                        help="directory written by run.py --math-accuracy")
    parser.add_argument("--target", metavar="NAME",
                        default=targets.default_target(),
                        help="which target's baseline to compare against "
                             "(default: the table's default target)")
    parser.add_argument("--baseline", default=None,
                        help="explicit baseline file; overrides --target")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--record", action="store_true",
                       help="update the baseline with measured maxima")
    group.add_argument("--check", action="store_true",
                       help="enforce baseline, tolerance, class and sign")
    args = parser.parse_args(argv)
    baseline = args.baseline or baseline_for(args.target)
    try:
        if args.record:
            freestanding = parse_output(os.path.join(args.out,
                                                     "freestanding.txt"))
            oracle = parse_output(os.path.join(args.out,
                                               "longdouble.txt"))
            if set(freestanding) != set(oracle):
                raise RuntimeError("freestanding.txt and longdouble.txt "
                                   "cover different cases")
            references = {}
            for key, (high, low) in oracle.items():
                if low is None:
                    raise RuntimeError("longdouble.txt has no hi/lo pair for "
                                       "%s %s" % key)
                references[key] = (reference_entry(high, low,
                                                   width_of(key[0])),
                                   width_of(key[0]))
            measured, counts, problems = measure(freestanding, references,
                                                 limit=None)
            if problems:
                raise RuntimeError("cannot record:\n  " + "\n  ".join(problems))
            require_functions(measured, "measured output")
            record(baseline, measured)
            write_case_counts(case_counts_path(baseline), counts)
            return 0
        check(args.out, baseline)
        return 0
    except RuntimeError as error:
        return fail(str(error))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
