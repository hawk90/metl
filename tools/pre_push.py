#!/usr/bin/env python3
"""Run, before a push, every CI check that can run on this machine.

WHY. CI is the authority, but a round trip through it costs tens of minutes,
and most of what it checks does not need its runners. The 1.0.0 follow-up that
moved CI to ubuntu-26.04 was pushed with only CI watching, and the first red job
was a GCC 15 -Werror diagnostic that the GCC installed on the maintainer's
machine reproduced exactly. This script is the habit that would have caught it,
made automatic: `pre-commit install` registers it as a pre-push hook.

WHAT RUNS, cheapest first, stopping at the first failure -- and, except with
--quick, only on a tree that is the commit being pushed: an uncommitted edit or
an untracked file would be tested here and be missing on CI.

  1. every tools/*.py --self-test   -- the checkers can still fail
  2. the source gates               -- docs, API contract, progress guarantees,
                                       the CI merge boundary, compile-fail cases
  3. Release + -Werror builds and ctest, once per compiler found:
       the default `c++` and the newest `g++-NN` on PATH. GCC and Clang
       disagree about warnings, and CI builds with both.
  4. an ASan + UBSan Debug build and ctest, as the `sanitizers / asan-ubsan`
     job does.
  5. the mutation gate (tools/check_mutants.py) for the mutants of the headers
     this branch changes, which also catches a mutant whose anchor text a
     change has moved. CI runs every mutant, split across the `mutants` shards.
  5b. the last release's tests and examples built and run against this
     include/ (tools/check_source_compat.py), as the `source-compat` job does
     -- only when this branch changes include/ or the checker, the two inputs
     that can change its result. About two minutes.
  6. every test built and run through the amalgamation
     (tools/check_amalgamation.py), as the `amalgamation` job does.
  7. clang-tidy, as a DELTA: the same local binary over the merge-base with
     origin/main and over this tree, failing if any check fires more often
     in a file than it did. CI's baseline (tools/clang_tidy_baseline.txt)
     cannot be checked here -- the findings depend on the clang-tidy version
     -- but a change that adds findings adds them under any version. Skipped, and said so, when no clang-tidy is installed.
  8. every TU under a consumer's warning flags, as the `consumer-warnings`
     job does. The flags and the compiler/standard matrix are read from
     ci.yml, so there is one list.
  9. source-based coverage against its floors (tools/coverage.py), as the
     `coverage` job does -- the default build only: the job's --configurations
     adds four more instrumented builds. On macOS the profile tools come from Xcode: the
     Homebrew llvm-profdata cannot read Apple clang's profiles.

  Step 4b adds two more builds: ASan+UBSan at METL_HARDENING=0, and
  -fno-exceptions -fno-rtti -- the configurations that differ most from the
  default, and the two that found defects the default build did not.

WHAT DOES NOT, and why:
  * Measured on CI's toolchains, where a local number is a different
    measurement: the ARM size/stack/RAM budgets and instruction counts
    (tools/check_size.py says so at length), and the clang-tidy ABSOLUTE count
    (step 7 compares within one local binary instead).
  * Toolchains a workstation rarely has: QEMU, Zephyr, ESP-IDF, arm-hints,
    the cross and big-endian jobs, MSVC.
  * Further full builds, left to CI for time: TSan, LTO, ASan at
    RelWithDebInfo, C++20 and CRC-table-off in config-matrix. Each would add a
    complete build and test run to every push.
  * Packaging and tooling with their own dependencies: conan, install-check,
    fuzz-smoke (libFuzzer), bench-smoke, docs (Doxygen).

A gate left to CI is found red on a pushed branch instead of here; the
amalgamation's exit codes, the clang-tidy ratchet, a mutant's anchor and a
consumer's -Wconversion all were, before they moved into this script.

Build directories live under build-prepush/ and are reused, so a second push
only recompiles what changed.

Usage:
    tools/pre_push.py            # what the hook runs
    tools/pre_push.py --quick    # steps 1-2 only (no builds)
                                 # (also what a docs-only branch gets: docs/,
                                 # changelog.d/, top-level *.md)
    git push --no-verify         # skip the hook (CI still runs everything)
"""

import argparse
import collections
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
BUILD_ROOT = REPO / "build-prepush"
GATES = [
    ["tools/check_docs.py"],
    ["tools/check_api_contract.py"],
    ["tools/check_layout.py"],
    ["tools/check_probe_coverage.py"],
    ["tools/check_source_rules.py"],
    ["tools/check_antipatterns.py"],
    ["tools/check_tiers.py"],
    ["tools/check_progress_guarantee.py"],
    ["tools/check_conformance.py", "--base", "origin/main"],
    ["tools/check_ci_gate.py"],
    ["tools/check_compile_fail.py"],
    ["tools/check_changelog.py", "--base", "origin/main"],
    # Step 5 finds the same thing only after three builds.
    ["tools/check_mutants.py", "--check-anchors"],
]


def step(title, command, **kwargs):
    """Runs one command, printing only a status line unless it fails."""
    started = time.monotonic()
    print(f"  {title} ...", end="", flush=True)
    # This script runs from git's pre-push hook, where git exports GIT_DIR and
    # friends. A checker that then runs git in a temporary directory (the
    # self-test fixtures do) would be answered about the real repository, so
    # every step gets an environment without them.
    merged = {**os.environ, **kwargs.pop("env", {})}
    env = {name: value for name, value in merged.items() if not name.startswith("GIT_")}
    result = subprocess.run(command, cwd=REPO, capture_output=True, text=True, env=env, **kwargs)
    elapsed = time.monotonic() - started
    if result.returncode != 0:
        print(f" FAILED ({elapsed:.0f}s)")
        output = (result.stdout + result.stderr).strip().splitlines()
        # Start at the first diagnostic, not at the tail: a parallel build's
        # last lines are other jobs finishing, not the reason it stopped.
        first = next((i for i, line in enumerate(output)
                      if re.search(r"\berror\b|FAIL|Failed", line)), max(0, len(output) - 40))
        print("\n".join("      | " + line for line in output[max(0, first - 4):first + 36]))
        return False
    print(f" ok ({elapsed:.0f}s)")
    return True


def untested_push():
    """Why this tree is not what the push carries, or None.

    Every step below builds and tests the working tree, but the push carries
    commits: an edit not committed, or a new file not added, would be tested
    here and missing on CI -- a header the commit includes but does not hold
    passes this hook and fails every CI job. pre-commit names the commit being
    pushed in PRE_COMMIT_TO_REF; pushing another branch than the one checked
    out would test the wrong tree entirely."""
    env = {name: value for name, value in os.environ.items() if not name.startswith("GIT_")}
    head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=REPO, capture_output=True, text=True,
                          env=env).stdout.strip()
    pushed = os.environ.get("PRE_COMMIT_TO_REF", "")
    if pushed and head and pushed != head:
        return (f"the push carries {pushed[:9]}, but this tree is HEAD {head[:9]}. Check out the "
                f"branch being pushed and push from there.")
    status = subprocess.run(["git", "status", "--porcelain"], cwd=REPO, capture_output=True, text=True,
                            env=env)
    if status.returncode != 0:
        return f"`git status` failed: {status.stderr.strip()}"
    if status.stdout.strip():
        listing = "\n".join("      | " + line for line in status.stdout.splitlines()[:20])
        return ("the working tree differs from the commit being pushed, so the checks would test "
                "files the push does not carry. Commit or stash these (or add them to .gitignore):\n"
                + listing)
    return None


def newest_gcc():
    """The highest-numbered g++-NN on PATH, or a `g++` that really is GCC."""
    versions = []
    for directory in os.environ.get("PATH", "").split(os.pathsep):
        try:
            names = os.listdir(directory)
        except OSError:
            continue
        for name in names:
            match = re.fullmatch(r"g\+\+-(\d+)", name)
            if match:
                versions.append((int(match.group(1)), name))
    if versions:
        return max(versions)[1]
    gxx = shutil.which("g++")
    if gxx:
        banner = subprocess.run([gxx, "--version"], capture_output=True, text=True).stdout
        if "Free Software Foundation" in banner:  # not Apple's clang alias
            return "g++"
    return None


def build_and_test(name, cxx, cmake_args):
    build_dir = BUILD_ROOT / name
    env = dict(os.environ, CXX=cxx)
    configure = ["cmake", "-B", str(build_dir), "-S", str(REPO), "-DMETL_BUILD_EXAMPLES=ON",
                 "-DMETL_INSTALL=OFF", *cmake_args]
    jobs = str(os.cpu_count() or 2)
    return (step(f"{name}: configure", configure, env=env)
            and step(f"{name}: build", ["cmake", "--build", str(build_dir), "-j", jobs])
            and step(f"{name}: ctest", ["ctest", "--test-dir", str(build_dir), "-j", jobs,
                                        "--output-on-failure"]))


def branch_changes():
    """(merge-base with origin/main, files this branch changes), or ("", []).

    Without a merge-base, `git diff HEAD` would list only uncommitted files --
    none, on a clean tree -- and read as "this branch changes nothing"."""
    base = subprocess.run(["git", "merge-base", "HEAD", "origin/main"], cwd=REPO,
                          capture_output=True, text=True).stdout.strip()
    if not base:
        return "", []
    changed = subprocess.run(["git", "diff", "--name-only", base], cwd=REPO,
                             capture_output=True, text=True).stdout.split()
    return base, changed


def source_compat(python, base, changed):
    """tools/check_source_compat.py, when this branch changes what it reads.

    The check builds the last release's tree with this include/ in its place,
    so only include/ and the checker's own EXPECTED_BREAKS can change its
    result. #461 changed a detail:: signature an old test called, and only CI
    found it."""
    if not base:
        print("  (no merge-base with origin/main, so what this branch changes is unknown: "
              "fetch origin; CI's source-compat job is the only check)")
        return True
    inputs = [name for name in changed
              if name.startswith("include/") or name == "tools/check_source_compat.py"]
    if not inputs:
        print("  (neither include/ nor the checker changed -- CI's source-compat job still runs)")
        return True
    return step(f"check_source_compat.py ({len(inputs)} input(s) changed)",
                [python, "tools/check_source_compat.py"])


def find_clang_tidy():
    found = shutil.which("clang-tidy")
    if found:
        return found
    for candidate in ("/opt/homebrew/opt/llvm/bin/clang-tidy", "/usr/local/opt/llvm/bin/clang-tidy"):
        if Path(candidate).is_file():
            return candidate
    return None


def tidy_findings(python, tidy, source_dir, build_dir, env):
    """The distinct-finding lines of clang_tidy_report.py over `source_dir`.

    Both trees are configured with the same compiler and environment in the
    same run. The flags in compile_commands.json decide which #if branches
    clang-tidy sees, so a base measured under one PATH (a shell) and a head
    under another (git's hook) once differed by 136 findings."""
    configure = ["cmake", "-B", str(build_dir), "-S", str(source_dir), "--fresh",
                 "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "-DMETL_BUILD_DOCS=OFF", "-DMETL_INSTALL=OFF",
                 f"-DCMAKE_CXX_COMPILER={shutil.which('c++') or 'c++'}"]
    if sys.platform == "darwin":
        # CMake no longer writes -isysroot into compile_commands.json, and a
        # clang-tidy that is not Apple's then cannot find <cstdlib>: 67 of 71
        # headers stopped at that error and read as clean.
        sdk = subprocess.run(["xcrun", "--show-sdk-path"], capture_output=True, text=True).stdout.strip()
        if sdk:
            configure.append(f"-DCMAKE_OSX_SYSROOT={sdk}")
    subprocess.run(configure, cwd=source_dir, capture_output=True, check=True, env=env)
    report = subprocess.run([python, str(source_dir / "tools" / "clang_tidy_report.py"),
                             "-p", str(build_dir), "--clang-tidy", tidy],
                            cwd=source_dir, capture_output=True, text=True, check=True, env=env).stdout
    lines = report.split("Distinct findings:", 1)[-1].splitlines()
    # Line numbers move with any edit above a finding, so they are dropped --
    # but the result is a COUNT per message, not a set: two findings with the
    # same message in one file are two findings, and a new one must show.
    return collections.Counter(re.sub(r":\d+:\d+:", ":", line.strip())
                               for line in lines if "warning:" in line)


def _by_check(findings):
    """The findings counted per file and check, without their messages.

    A message can name what it found: `constructor does not initialize these
    fields: next_, active_`. Initialize one of the two and the message changes
    while the finding count stays the same, so a comparison of messages read
    the fix as one finding gone and one new, and blocked the push. Counted per
    check, a finding is new only when its check fires more often in that file.
    The cost: in one file, fixing one finding of a check while adding another
    of the same check reads as no change."""
    counts = collections.Counter()
    for line, count in findings.items():
        counts[re.sub(r" warning: .*(\[[^\]]+\])$", r" \1", line)] += count
    return counts


BASELINE = "tools/clang_tidy_baseline.txt"


def _baseline_by_check(text):
    """tools/clang_tidy_baseline.txt's entries counted per file and check, as
    _by_check counts findings."""
    counts = collections.Counter()
    for line in text.splitlines():
        match = re.match(r"(\d+) (.+)$", line)
        if match and not line.startswith("#"):
            counts.update(_by_check(collections.Counter({match.group(2): int(match.group(1))})))
    return counts


def stale_baseline(before, after, base_baseline, head_baseline):
    """The baseline keys this change made findings of disappear from, without
    lowering the baseline by as many. CI's clang-tidy job fails on a baseline
    entry that occurs less often than listed, so slack cannot hide a new
    finding; a local clang-tidy of another version can count a file differently,
    so this compares what the change removed, not the absolute counts.
    Returns [(key, removed here, lowered in the baseline)]."""
    gone = _by_check(before) - _by_check(after)
    base_counts, head_counts = _baseline_by_check(base_baseline), _baseline_by_check(head_baseline)
    stale = []
    for key, removed in sorted(gone.items()):
        if key not in base_counts:
            continue
        lowered = base_counts[key] - head_counts.get(key, 0)
        if lowered < min(removed, base_counts[key]):
            stale.append((key, removed, lowered))
    return stale


def clang_tidy_delta(python):
    tidy = find_clang_tidy()
    if tidy is None:
        print("  (no clang-tidy installed -- CI's clang-tidy job is the only check)")
        return True
    base = subprocess.run(["git", "merge-base", "HEAD", "origin/main"], cwd=REPO,
                          capture_output=True, text=True).stdout.strip()
    if not base:
        print("  (no merge-base with origin/main -- skipped)")
        return True
    started = time.monotonic()
    # Which binary ran is part of the result: two installed clang-tidys can
    # disagree about the same line, and the counts are only comparable within
    # one of them.
    print(f"  clang-tidy ({tidy}) over {base[:9]} and this tree ...", end="", flush=True)
    env = {name: value for name, value in os.environ.items() if not name.startswith("GIT_")}
    base_tree = BUILD_ROOT / "tidy-base"
    try:
        if base_tree.exists():
            subprocess.run(["git", "worktree", "remove", "--force", str(base_tree)], cwd=REPO,
                           capture_output=True, env=env)
        subprocess.run(["git", "worktree", "add", "--detach", str(base_tree), base], cwd=REPO,
                       capture_output=True, check=True, env=env)
        try:
            before = tidy_findings(python, tidy, base_tree, base_tree / "build-tidy", env)
        finally:
            subprocess.run(["git", "worktree", "remove", "--force", str(base_tree)], cwd=REPO,
                           capture_output=True, env=env)
        after = tidy_findings(python, tidy, REPO, BUILD_ROOT / "tidy-head", env)
    except subprocess.CalledProcessError as error:
        # The command's own output is the diagnosis; the exception text alone
        # says only which command exited non-zero.
        detail = error.stderr or error.stdout or ""
        if isinstance(detail, bytes):
            detail = detail.decode(errors="replace")
        print(f" FAILED to run\n      | {error}")
        print("\n".join("      | " + line for line in detail.strip().splitlines()[-30:]))
        return False
    elapsed = time.monotonic() - started
    added = sorted((_by_check(after) - _by_check(before)).elements())
    if added:
        # A real regression is deterministic; run this tree once more so a
        # one-off difference is reported as such instead of blocking the push.
        again = tidy_findings(python, tidy, REPO, BUILD_ROOT / "tidy-head", env)
        if again != after:
            print(f" (first run: {sum(after.values())} findings, second: {sum(again.values())};"
                  f" clang-tidy output differed between two runs)", end="")
        after = again
        added = sorted((_by_check(after) - _by_check(before)).elements())
    total_before, total_after = sum(before.values()), sum(after.values())
    if added:
        print(f" FAILED ({elapsed:.0f}s): {total_before} -> {total_after} distinct findings, "
              f"{len(added)} new")
        # The messages of the checks that grew, for what to look at.
        grown = set(added)
        for line in sorted((after - before).elements()):
            if next(iter(_by_check(collections.Counter([line]))), None) in grown:
                print(f"      | {line}")
        return False
    base_baseline = subprocess.run(["git", "show", f"{base}:{BASELINE}"], cwd=REPO,
                                   capture_output=True, text=True).stdout
    head_baseline = (REPO / BASELINE).read_text(encoding="utf-8")
    stale = stale_baseline(before, after, base_baseline, head_baseline)
    if stale:
        print(f" FAILED ({elapsed:.0f}s): findings this change removed are still in {BASELINE};"
              f" lower or delete them, as CI's clang-tidy job requires")
        for key, removed, lowered in stale:
            print(f"      | {key}: {removed} fewer here, baseline lowered by {lowered}")
        return False
    print(f" ok ({elapsed:.0f}s): {total_before} -> {total_after} distinct findings")
    return True


def consumer_matrix():
    """(flags, [(cxx, std), ...]) from the consumer-warnings job in ci.yml."""
    text = (REPO / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
    job = text[text.index("\n  consumer-warnings:\n"):]
    job = job[:re.search(r"\n  [a-z][a-z0-9-]*:\n", job[1:]).start() + 1]
    flags_block = re.search(r"METL_CONSUMER_WARNINGS: >-\n((?:[ \t]+[^\n]*\n)+?)\n", job)
    flags = " ".join(flags_block.group(1).split()) if flags_block else ""
    # One matrix entry per `- `, in flow ({ cxx: g++, std: c++17 }) or block style.
    cells = []
    for entry in re.split(r"\n\s*- ", job.split("include:", 1)[-1].split("\n    steps:", 1)[0])[1:]:
        cxx, std = re.search(r"\bcxx: ([^,}\s]+)", entry), re.search(r"\bstd: ([^,}\s]+)", entry)
        if cxx and std:
            cells.append((cxx.group(1), std.group(1)))
    return flags, cells


def consumer_warnings():
    flags, cells = consumer_matrix()
    # Read from ci.yml, so a reformatted job must not turn this step into one
    # that checks nothing and passes.
    if not flags or not cells:
        print("  FAILED: could not read METL_CONSUMER_WARNINGS and the cxx/std matrix from the "
              "consumer-warnings job in .github/workflows/ci.yml; update consumer_matrix() in "
              "tools/pre_push.py to the job's new layout")
        return False
    gcc = newest_gcc()
    files = sorted(str(p.relative_to(REPO)) for pattern in ("tests/**/*.cpp", "fuzz/*.cpp", "examples/**/*.cpp")
                   for p in REPO.glob(pattern)
                   if not str(p.relative_to(REPO)).startswith(("tests/embedded/", "tests/compile_fail/")))
    for cxx, std in cells:
        local = gcc if cxx == "g++" else cxx
        if local is None or shutil.which(local) is None:
            print(f"  ({cxx} not found -- CI's consumer-warnings / {cxx} is the only check)")
            continue
        command = [sys.executable, "-c", CONSUMER_WORKER, local, std, flags, *files]
        if not step(f"{local} -std={std}: {len(files)} TUs", command):
            return False
    return True


# Compiles each TU with -fsyntax-only in parallel and prints the first failure.
CONSUMER_WORKER = """
import concurrent.futures, os, subprocess, sys
cxx, std, flags, files = sys.argv[1], sys.argv[2], sys.argv[3].split(), sys.argv[4:]
def one(f):
    r = subprocess.run([cxx, f"-std={std}", "-fsyntax-only", "-Iinclude", "-Itests", "-Ifuzz",
                        *flags, "-Werror", f], capture_output=True, text=True)
    return f, r.returncode, r.stdout + r.stderr
with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
    failed = [(f, out) for f, code, out in pool.map(one, files) if code != 0]
for f, out in failed[:3]:
    print("FAIL", f)
    print(out)
sys.exit(1 if failed else 0)
"""


def qemu_toolchain_usable() -> bool:
    """Whether arm-none-eabi-g++ with picolibc, and qemu-system-arm, are here."""
    if shutil.which("arm-none-eabi-g++") is None or shutil.which("qemu-system-arm") is None:
        return False
    probe = subprocess.run(["arm-none-eabi-g++", "--specs=picolibc.specs", "-E", "-x", "c++", "-"],
                           input="", capture_output=True, text=True, check=False)
    return probe.returncode == 0


# A branch that changes only these builds nothing a compiler reads, so steps 3
# onward cannot fail on it: they rebuilt and reran the whole suite for a
# paragraph of SCOPE.md. The source gates in step 2 still run -- check_docs reads
# these files, check_changelog the fragments -- and CI still runs everything.
DOCS_ONLY = re.compile(r"^(?:docs/[^/]+\.md|docs/assets/.*|changelog\.d/.*|[^/]+\.md|LICENSE|NOTICE)$")


def docs_only(changed):
    """True when every changed path is prose that no build reads."""
    return bool(changed) and all(DOCS_ONLY.match(path) for path in changed)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--quick", action="store_true", help="self-tests and source gates only")
    args = parser.parse_args()
    sys.stdout.reconfigure(line_buffering=True)
    python = sys.executable

    print("pre-push: the CI checks that can run on this machine")
    if not args.quick:
        problem = untested_push()
        if problem:
            print(f"pre-push: FAILED before any check ran: {problem}")
            return 1
    print("1. checker self-tests")
    for tool in sorted((REPO / "tools").glob("*.py")):
        if "--self-test" in tool.read_text(encoding="utf-8") and tool.name != Path(__file__).name:
            if not step(tool.name, [python, str(tool), "--self-test"]):
                return 1

    print("2. source gates")
    for gate in GATES:
        if not step(gate[0], [python, *gate]):
            return 1
    if args.quick:
        print("pre-push: --quick, builds skipped")
        return 0
    _, changed = branch_changes()
    if docs_only(changed):
        print(f"pre-push: this branch changes only documentation ({len(changed)} file(s)), "
              "so the builds are skipped; CI runs them")
        return 0

    print("3. Release + -Werror builds")
    werror = ["-DCMAKE_BUILD_TYPE=Release", "-DMETL_WARNINGS_AS_ERRORS=ON"]
    if not build_and_test("release-c++", "c++", werror):
        return 1
    gcc = newest_gcc()
    if gcc is None:
        print("  (no GCC on PATH -- CI's release-werror / gcc is the only GCC check)")
    elif not build_and_test(f"release-{gcc}", gcc, werror):
        return 1

    print("4. ASan + UBSan")
    sanitizers = ["-DCMAKE_BUILD_TYPE=Debug", "-DMETL_ENABLE_ASAN=ON", "-DMETL_ENABLE_UBSAN=ON",
                  "-DMETL_WARNINGS_AS_ERRORS=ON"]
    if not build_and_test("sanitizers", "c++", sanitizers):
        return 1
    # Every METL_ASSERT a test trips is logged; the ratchet says how many each
    # header may still leave untripped (#364). Asserts are live in this build.
    if not step("check_assert_trips.py", [python, "tools/check_assert_trips.py",
                                          "--build-dir", str(BUILD_ROOT / "sanitizers")]):
        return 1

    print("4b. the two configurations most likely to differ")
    # METL_ASSERT stripped: what a misuse does when only METL_HARDEN is left.
    if not build_and_test("sanitizers-hardening-none", "c++",
                          sanitizers + ["-DCMAKE_CXX_FLAGS=-DMETL_HARDENING=0"]):
        return 1
    # The library's primary embedded configuration, on the host.
    if not build_and_test("no-exceptions", "c++", ["-DCMAKE_BUILD_TYPE=Debug", "-DMETL_WARNINGS_AS_ERRORS=ON",
                                                   "-DCMAKE_CXX_FLAGS=-fno-exceptions -fno-rtti"]):
        return 1

    print("5. mutation gate (mutants of the headers this branch changes)")
    # CI runs the whole set (ci.yml `mutants`). Locally, a mutant can
    # only start surviving -- or stop applying, which is the anchor drift this
    # step exists to catch before CI -- if its header changed, so those are run.
    # A change to the gate itself runs everything.
    base, changed = branch_changes()
    if not base:
        print("  (no merge-base with origin/main, so what this branch changes is unknown: "
              "fetch origin; CI runs every mutant)")
    sys.path.insert(0, str(REPO / "tools"))
    import check_mutants  # noqa: E402 -- it loads the mutants from tools/mutants/
    everything = "tools/check_mutants.py" in changed
    selected = [m for m in check_mutants.MUTANTS
                if everything or m["file"] in changed or m["source"] in changed]
    if not selected:
        if base:
            print("  (no mutated header changed -- CI runs all of them)")
    else:
        # The tree CI's `mutants` job builds: Debug, without -Werror. A mutant
        # is a behaviour change; one that only trips a warning (a variable left
        # unused by a deleted check) is still a mutant to kill, not a build error.
        build_dir = BUILD_ROOT / "mutants"
        jobs = str(os.cpu_count() or 2)
        command = [python, "tools/check_mutants.py", "--build-dir", str(build_dir)]
        # The qemu: mutants need the ARM toolchain with picolibc, and QEMU;
        # CI's qemu-conformance job runs them when they are not here. A
        # toolchain without picolibc.specs (Homebrew's) cannot build them.
        if not qemu_toolchain_usable():
            command += ["--skip-kinds", "qemu"]
            print("  (no ARM toolchain with picolibc, or no QEMU, here: the qemu: mutants are left to CI)")
        if not everything:
            command += ["--files", ",".join(changed)]
        if not (step("mutants: configure", ["cmake", "-B", str(build_dir), "-S", str(REPO),
                                            "-DCMAKE_BUILD_TYPE=Debug", "-DMETL_INSTALL=OFF"])
                and step("mutants: build", ["cmake", "--build", str(build_dir), "-j", jobs])
                and step(f"check_mutants.py ({len(selected)} mutants)", command)):
            return 1

    print("5b. source compatibility with the last release")
    if not source_compat(python, base, changed):
        return 1

    print("6. amalgamation")
    if not step("check_amalgamation.py", [python, "tools/check_amalgamation.py"]):
        return 1

    print("7. clang-tidy delta against origin/main")
    if not clang_tidy_delta(python):
        return 1

    print("8. consumer warning flags")
    if not consumer_warnings():
        return 1

    print("9. coverage floors")
    env = None
    xcrun = shutil.which("xcrun")
    if xcrun:
        profdata = subprocess.run([xcrun, "-f", "llvm-profdata"], capture_output=True, text=True).stdout.strip()
        if profdata:
            env = {"PATH": f"{Path(profdata).parent}{os.pathsep}{os.environ.get('PATH', '')}"}
    if not step("coverage.py", [python, "tools/coverage.py"], **({"env": env} if env else {})):
        return 1

    print("pre-push: all local checks passed (ARM budgets, QEMU, Zephyr and ESP-IDF run on CI)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
