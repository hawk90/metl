#!/usr/bin/env python3
"""Deduplicating clang-tidy runner for METL's public headers.

Why this exists
---------------
METL is header-only, so there is nothing to analyse but headers. clang-tidy
needs a translation unit, so the CI job compiles each public header as its
own TU. With `HeaderFilterRegex: '.*'` every one of those runs also reports
the findings of every header it includes -- and METL's headers include each
other heavily. One finding is therefore reported once per includer.

Measured 2026-08-19 (clang-tidy 22, `include/metl/**.hpp`):

    raw warning lines   2564
    distinct findings    546      <- 79% of the raw count is echo

The duplication is a *reporting* problem, not an analysis problem, and the
tempting fix is the wrong one. Narrowing to main-file diagnostics
(`--header-filter='$^'`) drops the raw count to 528 with no duplication, but
it also loses 18 real findings: diagnostics that only exist when a header is
instantiated from another header's context (the `cert-dcl58-cpp` hits in
lock.hpp / register_access.hpp, the const-data-member hits in
fixed_function.hpp / function_ref.hpp) never fire when that header is
compiled alone. So this script keeps the wide analysis and deduplicates the
report instead.

Size the backlog off the distinct count. The raw number makes a day of work
look like a rewrite.

Usage:
    tools/host/clang_tidy_report.py [-p BUILD_DIR] [--baseline FILE] [--clang-tidy PATH]

    -p BUILD_DIR     directory holding compile_commands.json (default: build)
    --baseline FILE  exit 1 unless the findings are exactly the ones FILE
                     accepts (tools/host/clang_tidy_baseline.txt in CI). A finding
                     FILE does not list fails, and so does a listed one that no
                     longer occurs: the change that fixes a finding deletes its
                     line, so the file never holds room for a new one.
    --write-baseline FILE
                     write the findings of this run to FILE in baseline form
    --clang-tidy P   clang-tidy binary (default: clang-tidy on PATH)
    --self-test      check the comparison and the failure classification
                     against fixed outputs

Why a list, not a count: a count passes a change that fixes one finding and
adds another, and says nothing about which findings are accepted. The list
names each one. A finding is keyed by file, message and check names, without
its line and column, so an edit above it does not churn the file; the same
key occurring twice in a file is counted, and the count is part of the entry.
A fix that changes a finding's message (a field list that loses a name) reads
as one entry gone and one new, and the baseline diff then shows exactly that.

The findings depend on the clang-tidy version: a newer binary knows more
checks. The baseline is CI's (ubuntu-26.04's clang-tidy); a local run with
another version will not match it, which is why tools/pre_push.py compares
two local runs instead. Regenerate the file in the change that moves CI's
clang-tidy, so its diff shows what the new version adds.

A header clang-tidy could not analyse -- a compiler error, or a run that
failed outright -- is a failure whatever the baseline says. It contributes no
findings, so it would otherwise read as a clean header: its entries would
read as fixed, and a header with none would hide its new findings.
"""

import argparse
import collections
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FINDING = re.compile(r"^[^ ]+:\d+:\d+: warning: .*\[([a-z][^]]*)\]$")
COMPILE_ERROR = re.compile(r"^[^ ]+:\d+:\d+: (?:fatal )?error: ")
WARNING = re.compile(r":\d+:\d+: warning: ")


def tally(raw):
    """(distinct findings, raw finding lines, unparsed warning lines) of
    clang-tidy's combined output. A warning line FINDING does not recognise --
    a path with a space, a format a new clang-tidy prints -- would otherwise
    drop out of the comparison, and its finding with it."""
    lines = [line.replace(f"{REPO}/", "") for line in raw.splitlines()]
    findings = [line for line in lines if FINDING.match(line)]
    unparsed = [line for line in lines if WARNING.search(line) and not FINDING.match(line)]
    return sorted(set(findings)), findings, unparsed


def unanalysed(header, returncode, stdout, stderr):
    """Why `header` was not analysed, or None if clang-tidy got through it.

    clang-tidy exits 1 for warnings as well as for errors, so the status alone
    cannot tell them apart: a compiler error shows as an `error:` diagnostic
    and as "Error while processing" on stderr. Any other status is a crash."""
    errors = [line for line in stdout.splitlines() if COMPILE_ERROR.match(line)]
    if errors:
        return f"{header}: {errors[0]}"
    stderr_errors = [line for line in stderr.splitlines() if line.startswith("Error")]
    if stderr_errors:
        return f"{header}: {stderr_errors[-1]}"
    if returncode not in (0, 1):
        return f"{header}: clang-tidy exited {returncode}"
    return None


LOCATION = re.compile(r":\d+:\d+: warning: ")
BASELINE_LINE = re.compile(r"^(\d+) (\S.*)$")


def key(finding):
    """`finding` without its line and column: what a baseline entry names."""
    return LOCATION.sub(": warning: ", finding, count=1)


def keyed(distinct):
    """The distinct findings counted per key."""
    return collections.Counter(key(line) for line in distinct)


def read_baseline(text):
    """(Counter of key -> count, malformed lines) of a baseline file's text.
    A line is `<count> <key>`; blank lines and `#` comments are skipped. A
    malformed line is reported, not skipped, as a dropped entry would
    turn its findings into new ones with no hint why."""
    entries, malformed = collections.Counter(), []
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        match = BASELINE_LINE.match(line)
        if not match or int(match.group(1)) < 1 or match.group(2) in entries:
            malformed.append(f"line {number}: {line}")
            continue
        entries[match.group(2)] = int(match.group(1))
    return entries, malformed


BASELINE_HEADER = """\
# clang-tidy findings accepted in METL's public headers, as CI's clang-tidy
# reports them (tools/host/clang_tidy_report.py --baseline; the format and the
# rules are in that script's docstring). One entry per file, message and
# check, without line numbers: `<count> <file>: warning: <message> [check]`.
#
# The CI job fails on a finding not listed here, and on an entry whose
# finding is gone or occurs a different number of times. The change that
# fixes a finding deletes or lowers its entry; a change that must add one
# says why in its description.
"""


def write_baseline(entries):
    """The text of a baseline file holding `entries` (key -> count)."""
    return BASELINE_HEADER + "".join(f"{count} {name}\n" for name, count in sorted(entries.items()))


def compare(found, accepted):
    """(exit code, lines) for the keyed findings `found` against the baseline
    `accepted`. Every key whose count differs is named, with the baseline line
    to write: the clang-tidy CI runs is often not the one installed locally,
    so the fix has to be readable from this output alone."""
    new = sorted(name for name in found if found[name] > accepted[name])
    gone = sorted(name for name in accepted if found[name] < accepted[name])
    if not new and not gone:
        return 0, [f"OK: {sum(found.values())} findings, exactly the {len(accepted)} "
                   "baseline entries."]
    lines = []
    if new:
        lines.append(f"FAIL: {len(new)} finding(s) the baseline does not accept. Fix them, "
                     "or add the line and say why in the change:")
        lines += [f"  {found[name]} {name}    (baseline: {accepted[name] or 'absent'})" for name in new]
    if gone:
        lines.append(f"FAIL: {len(gone)} baseline entr{'y' if len(gone) == 1 else 'ies'} "
                     "occur less often than listed. Lower or delete them in this change, "
                     "or the slack is room for a new finding to arrive unseen:")
        lines += [f"  {found[name]} {name}    (baseline: {accepted[name]})" if found[name]
                  else f"  delete: {accepted[name]} {name}" for name in gone]
    return 1, lines


def self_test():
    a = "include/metl/a.hpp: warning: w [readability-x]"
    b = "include/metl/b.hpp: warning: v [bugprone-y]"
    accepted = collections.Counter({a: 2, b: 1})
    for found, want, why in (
            ({a: 2, b: 1}, 0, "the baseline exactly"),
            ({a: 2, b: 1, "include/metl/c.hpp: warning: u [misc-q]": 1}, 1, "a new key"),
            ({a: 3, b: 1}, 1, "a key occurring more often"),
            ({a: 1, b: 1}, 1, "a key occurring less often"),
            ({a: 2}, 1, "a key that is gone"),
            ({a: 2, "include/metl/b.hpp: warning: v2 [bugprone-y]": 1}, 1,
             "one fixed and one new: the swap a count passes")):
        code, lines = compare(collections.Counter(found), accepted)
        if code != want:
            print(f"self-test FAILED: {why} gave exit {code}, expected {want}")
            return 1
    _, lines = compare(collections.Counter({a: 2}), accepted)
    if f"  delete: 1 {b}" not in lines:
        print(f"self-test FAILED: a gone entry did not name the line to delete: {lines}")
        return 1
    _, lines = compare(collections.Counter({a: 1, b: 1}), accepted)
    if not any(line.startswith(f"  1 {a}") for line in lines):
        print(f"self-test FAILED: a lowered entry did not give its new line: {lines}")
        return 1
    if key("include/metl/a.hpp:12:3: warning: w [readability-x]") != a:
        print("self-test FAILED: the key kept the line and column")
        return 1
    text = write_baseline(accepted)
    if read_baseline(text) != (accepted, []):
        print("self-test FAILED: a written baseline did not read back as written")
        return 1
    _, malformed = read_baseline(f"# c\n\n0 {a}\n2{a}\n1 {b}\n1 {b}\n")
    if len(malformed) != 3:
        print(f"self-test FAILED: malformed baseline lines not all reported: {malformed}")
        return 1
    cases = [
        (("a.hpp", 0, "", ""), False),
        (("a.hpp", 1, "x.hpp:1:2: warning: w [readability-x]", "1 warning generated."), False),
        (("a.hpp", 1, "x.hpp:1:2: error: unknown type name 'foo' [clang-diagnostic-error]",
          "Found compiler error(s)."), True),
        (("a.hpp", 0, "x.hpp:1:2: fatal error: 'y.hpp' file not found", ""), True),
        (("a.hpp", 1, "", "Error while processing a.hpp."), True),
        (("a.hpp", 1, "", "Error: no checks enabled."), True),
        (("a.hpp", -9, "", ""), True),
    ]
    for args, refused in cases:
        if (unanalysed(*args) is not None) != refused:
            print(f"self-test FAILED: {args} should {'' if refused else 'not '}be a failure")
            return 1
    # The same finding reported from two includers counts once; one carrying
    # two check names is one finding; a warning in a shape FINDING does not
    # match is reported, not dropped.
    raw = (f"{REPO}/include/metl/a.hpp:1:2: warning: w [readability-x]\n"
           f"{REPO}/include/metl/a.hpp:1:2: warning: w [readability-x]\n"
           "include/metl/b.hpp:3:4: warning: v [bugprone-y,cert-z]\n"
           "include/metl/b.hpp:3:4: note: expanded from here\n"
           "/dir with space/c.hpp:5:6: warning: u [misc-q]\n")
    distinct, findings, unparsed = tally(raw)
    if (len(distinct), len(findings)) != (2, 3):
        print(f"self-test FAILED: tally counted {len(distinct)} distinct of {len(findings)} raw, "
              f"expected 2 of 3")
        return 1
    if unparsed != ["/dir with space/c.hpp:5:6: warning: u [misc-q]"]:
        print(f"self-test FAILED: an unparsable warning line was not reported: {unparsed}")
        return 1
    print(f"self-test passed: a new, a gone, a more or less frequent and a swapped finding fail "
          f"against the baseline; {len(cases)} clang-tidy outcomes classified, "
          "including a compiler error, a missing include and a killed run; findings are "
          "deduplicated, and a warning line that cannot be parsed is reported")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-p", dest="build_dir", default="build")
    parser.add_argument("--baseline", type=Path, default=None)
    parser.add_argument("--write-baseline", type=Path, default=None)
    parser.add_argument("--clang-tidy", default="clang-tidy")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    sys.stdout.reconfigure(line_buffering=True)
    if args.self_test:
        return self_test()

    if not (Path(args.build_dir) / "compile_commands.json").is_file():
        print(f"error: {args.build_dir}/compile_commands.json not found.\n"
              f"       cmake -B {args.build_dir} -S . -DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
              file=sys.stderr)
        return 2

    # One TU per header, in parallel.
    def tidy(header):
        result = subprocess.run([args.clang_tidy, "-p", args.build_dir, "--quiet", str(header)],
                                capture_output=True, text=True)
        return header.relative_to(REPO), result

    headers = sorted((REPO / "include" / "metl").rglob("*.hpp"))
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 1) as pool:
        results = list(pool.map(tidy, headers))
    raw = "\n".join(result.stdout for _, result in results)
    failures = [reason for header, result in results
                if (reason := unanalysed(header, result.returncode, result.stdout, result.stderr))]

    # A finding is identified by file:line:col plus its message and check name --
    # the same finding reported from two includers is byte-identical apart from
    # ordering, so a set is the whole dedup.
    distinct, findings, unparsed = tally(raw)

    print(f"clang-tidy: {len(distinct)} distinct findings ({len(findings)} raw warning lines)")
    print()
    if distinct:
        print("By check:")
        # A finding can carry several check names ([a,b]); count it under each.
        by_check = collections.Counter(name for line in distinct
                                       for name in FINDING.match(line).group(1).split(","))
        for name, count in sorted(by_check.items(), key=lambda item: (-item[1], item[0])):
            print(f"  {count:6d}  {name}")
        print()
        print("Distinct findings:")
        for line in distinct:
            print(f"  {line}")

    if unparsed:
        print()
        print(f"FAIL: {len(unparsed)} warning line(s) are not in the form this report counts, so "
              "they are missing from the count above. Update FINDING:")
        for line in unparsed[:20]:
            print(f"  {line}")
        return 2

    if failures:
        print()
        print(f"FAIL: clang-tidy could not analyse {len(failures)} of {len(headers)} headers; "
              "their findings are missing from the count above:")
        for reason in failures:
            print(f"  {reason}")
        return 2

    if args.write_baseline is not None:
        args.write_baseline.write_text(write_baseline(keyed(distinct)))
        print(f"\nwrote {args.write_baseline}")
    if args.baseline is not None:
        accepted, malformed = read_baseline(args.baseline.read_text())
        print()
        if malformed:
            print(f"FAIL: {args.baseline} has {len(malformed)} malformed line(s); "
                  "an entry is `<count> <key>`, counted at least once, each key once:")
            for line in malformed:
                print(f"  {line}")
            return 2
        code, lines = compare(keyed(distinct), accepted)
        for line in lines:
            print(line)
        return code
    return 0


if __name__ == "__main__":
    sys.exit(main())
