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

  1. every script's --self-test     -- the checkers can still fail
  2. the source gates               -- docs, API contract, progress guarantees,
                                       the CI merge boundary, the include paths of
                                       the test sources that workflows compile
                                       without CMake, and the compile-fail
                                       cases with each compiler and standard ci.yml
                                       runs them with
  2b. the compile-only jobs: `mixed-abi` (intrusive_ptr across GCC and Clang
     both ways, and check_abi_tag.py as the job runs it), and, when an
     arm-none-eabi-g++ with C++ headers and newlib-nano is found ($METL_ARM_GXX,
     `git config metl.armGxx`, or PATH), the ARM checks that are not measurements: each core's recorded
     layouts, the invariant probes' symbol audits and their canary, the
     lock-free capability both ways and the mmio word width, as the
     `invariants` and `handle-atomics` jobs do. Flags, sources and the core
     matrix are read from the workflows. The same compiler then compiles every
     test for a core with compare-and-swap and one without, as
     `qemu-conformance` does before it runs them, and compares the fences of
     register_access.hpp (tools/target/check_barriers.py), as `arm-hints` does.
     With the GCC version CI uses, also the flash of each type alone
     (tools/target/check_type_sizes.py), as `invariants` does.
  2c. every TU under a consumer's warning flags, as the `consumer-warnings`
     job does. The flags and the compiler/standard matrix are read from
     ci.yml, so there is one list. Before the builds: it takes under a minute.
  3. Release + -Werror builds and ctest, once per compiler found:
       the default `c++` and the newest `g++-NN` on PATH. GCC and Clang
       disagree about warnings, and CI builds with both.
  4. an ASan + UBSan Debug build and ctest, as the `sanitizers / asan-ubsan`
     job does, with its UBSAN_OPTIONS and ASAN_OPTIONS read from ci.yml:
     without them a sanitizer report does not fail the test.
  5. the mutation gate (tools/host/check_mutants.py) for the mutants of the headers
     and the killing tests this branch changes, which also catches a mutant
     whose anchor text a change has moved. CI runs every mutant, split across
     the `mutants` shards.
  5b. the last release's tests and examples built and run against this
     include/ (tools/host/check_source_compat.py), as the `source-compat` job does
     -- only when this branch changes include/ or the checker, the two inputs
     that can change its result. About two minutes.
  6. every test built and run through the amalgamation
     (tools/host/check_amalgamation.py), as the `amalgamation` job does.
  7. clang-tidy, as a DELTA: the same local binary over the merge-base with
     origin/main and over this tree, keyed as CI's baseline is (file, message,
     check), failing unless tools/host/clang_tidy_baseline.txt changes by as much
     as the findings do. The baseline's absolute counts cannot be checked
     here -- the findings depend on the clang-tidy version -- but a change
     that adds or removes a finding does so under any version. Skipped, and
     said so, when no clang-tidy is installed.
  8. source-based coverage against its floors (tools/host/coverage.py), as the
     `coverage` job does -- the default build only: the job's --configurations
     adds four more instrumented builds. On macOS the profile tools come from Xcode: the
     Homebrew llvm-profdata cannot read Apple clang's profiles.

  Step 4b adds two more builds: ASan+UBSan at METL_HARDENING=0, and
  -fno-exceptions -fno-rtti -- the configurations that differ most from the
  default, and the two that found defects the default build did not.

WHAT DOES NOT, and why:
  * Measured on CI's toolchains, where a local number is a different
    measurement: the ARM size/stack/RAM budgets and instruction counts
    (tools/target/check_size.py says so at length), and the clang-tidy ABSOLUTE count
    (step 7 compares within one local binary instead).
  * Toolchains a workstation rarely has: QEMU, Zephyr, ESP-IDF, arm-hints,
    the cross and big-endian jobs, MSVC; compiler-floors (GCC 9, Clang 11 and
    arm-none-eabi GCC 10, in Ubuntu 20.04/22.04 containers) and
    compiler-ceiling (a pinned Clang newer than any release).
  * Further full builds, left to CI for time: TSan, LTO, ASan at
    RelWithDebInfo; config-matrix's C++20/23/26 and CRC-table-off builds and
    their GCC variants; host-test's Debug/Release/MinSizeRel per compiler
    (step 3 is Release only). Each would add a complete build and test run to
    every push.
  * Packaging and tooling with their own dependencies: conan, install-check,
    fuzz-smoke (libFuzzer), bench-smoke, docs (Doxygen).
  * Analysis run by GitHub's own workflows: CodeQL (codeql.yml) and the
    ClusterFuzzLite PR fuzzing (cflite-pr.yml).

A gate left to CI is found red on a pushed branch instead of here; the
amalgamation's exit codes, the clang-tidy ratchet, a mutant's anchor and a
consumer's -Wconversion all were, before they moved into this script.

Build directories live under build-prepush.noindex/ and are reused, so a second push
only recompiles what changed.

Usage:
    tools/pre_push.py            # what the hook runs
    tools/pre_push.py --quick    # steps 1-2 only (no builds)
                                 # (also what a docs-only branch gets: one that
                                 # tools/repo/classify_change.py calls documentation,
                                 # so CI skips its builds too)
    git push --no-verify         # skip the hook (CI still runs everything)
"""

import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(REPO / "tools" / folder) for folder in ("common", "host", "repo", "target")]
import check_mutants  # it loads the mutants from tools/host/mutants/
import clang_tidy_report
import classify_change
import check_type_sizes  # the cores whose sizes are recorded
import run_qemu_tests  # which tests run on a target, and which must not build
from common import clean_env, tool_file_at
# macOS does not index a directory whose name ends in .noindex. Under the plain name
# Spotlight indexed every object file the hook wrote, while the hook ran.
BUILD_ROOT = REPO / "build-prepush.noindex"
# What this run could not check, repeated in the last line: a note in the middle
# of five minutes of output went unread while the ARM step never ran.
NOT_CHECKED = []
# (seconds, title) of every step that ran, for write_times().
TIMES = []
GATES = [
    ["tools/source/check_docs.py"],
    ["tools/source/check_api_contract.py"],
    ["tools/source/check_layout.py"],
    ["tools/source/check_probe_coverage.py"],
    ["tools/source/check_source_rules.py"],
    ["tools/source/check_antipatterns.py"],
    ["tools/source/check_tiers.py"],
    ["tools/source/check_progress_guarantee.py"],
    ["tools/source/check_conformance.py", "--base", "origin/main"],
    ["tools/source/check_erase_if_registered.py"],
    ["tools/repo/check_ci_gate.py"],
    ["tools/repo/check_changelog.py", "--base", "origin/main"],
    # Step 5 finds the same thing only after three builds.
    ["tools/host/check_mutants.py", "--check-anchors"],
]


def run_step(command, **kwargs):
    """(result, seconds) of one command, printing nothing."""
    started = time.monotonic()
    # This script runs from git's pre-push hook, where git exports GIT_DIR and
    # friends. A checker that then runs git in a temporary directory (the
    # self-test fixtures do) would be answered about the real repository, so
    # every step gets an environment without them.
    merged = {**os.environ, **kwargs.pop("env", {})}
    env = {name: value for name, value in merged.items() if not name.startswith("GIT_")}
    result = subprocess.run(command, cwd=REPO, capture_output=True, text=True, env=env, **kwargs)
    return result, time.monotonic() - started


def report(title, result, elapsed):
    """Ends the status line of a step; its output only if it failed."""
    TIMES.append((elapsed, title))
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


def step(title, command, **kwargs):
    """Runs one command, printing only a status line unless it fails."""
    print(f"  {title} ...", end="", flush=True)
    return report(title, *run_step(command, **kwargs))


def steps(commands):
    """step() for each (title, command), several at a time, reported in order.

    For checkers, which take one core each and write only to temporary
    directories. Every one runs, so a push with two mistakes reports both."""
    with concurrent.futures.ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
        running = [(title, pool.submit(run_step, command)) for title, command in commands]
        passed = True
        for title, future in running:
            print(f"  {title} ...", end="", flush=True)
            passed = report(title, *future.result()) and passed
    return passed


def write_times(total):
    """The time of every step, longest first, in BUILD_ROOT/times.txt: pre-commit
    shows the hook's output only when it fails."""
    BUILD_ROOT.mkdir(exist_ok=True)
    lines = [f"{total:7.1f}  total"] + [f"{elapsed:7.1f}  {title}" for elapsed, title in sorted(TIMES, reverse=True)]
    (BUILD_ROOT / "times.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


def untested_push():
    """Why this tree is not what the push carries, or None.

    Every step below builds and tests the working tree, but the push carries
    commits: an edit not committed, or a new file not added, would be tested
    here and missing on CI -- a header the commit includes but does not hold
    passes this hook and fails every CI job. pre-commit names the commit being
    pushed in PRE_COMMIT_TO_REF; pushing another branch than the one checked
    out would test the wrong tree entirely."""
    env = clean_env()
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


def build_and_test(name, cxx, cmake_args, test_env=None):
    build_dir = BUILD_ROOT / name
    env = dict(os.environ, CXX=cxx)
    configure = ["cmake", "-B", str(build_dir), "-S", str(REPO), "-DMETL_BUILD_EXAMPLES=ON",
                 "-DMETL_INSTALL=OFF", *cmake_args]
    jobs = str(os.cpu_count() or 2)
    # --no-tests=error, as every ctest in ci.yml: a build that registered no
    # tests must not read as a passing run.
    return (step(f"{name}: configure", configure, env=env)
            and step(f"{name}: build", ["cmake", "--build", str(build_dir), "-j", jobs])
            and step(f"{name}: ctest", ["ctest", "--no-tests=error", "--test-dir", str(build_dir),
                                        "-j", jobs, "--output-on-failure"], env=test_env or {}))


def sanitizer_env(cxx):
    """UBSAN_OPTIONS and ASAN_OPTIONS from the `sanitizers` job's Test step in ci.yml.

    Without them a sanitizer REPORTS and the test still exits 0: a signed
    overflow under -fsanitize=undefined printed "runtime error" and passed
    here while CI, which halts on the first report, failed (#740). Read from
    ci.yml, so there is one list. Returns None when the job cannot be read.

    Apple clang has no LeakSanitizer: detect_leaks=1 aborts every test with
    "not supported on this platform". There the leak check is CI's alone."""
    job = workflow_job("ci.yml", "sanitizers")
    found = {name: re.search(rf'\b{name}: "([^"]+)"', job) for name in ("UBSAN_OPTIONS", "ASAN_OPTIONS")}
    if not all(found.values()):
        return None
    env = {name: match.group(1) for name, match in found.items()}
    version = subprocess.run([cxx, "--version"], capture_output=True, text=True).stdout
    if "Apple" in version:
        options = [o for o in env["ASAN_OPTIONS"].split(":") if not o.startswith("detect_leaks")]
        env["ASAN_OPTIONS"] = ":".join(options)
        print("  (Apple clang has no LeakSanitizer: leaks are checked by CI's sanitizers job only)")
    return env


def branch_changes():
    """(merge-base with origin/main, files this branch changes), or ("", []).

    Without a merge-base, `git diff HEAD` would list only uncommitted files --
    none, on a clean tree -- and read as "this branch changes nothing"."""
    base = subprocess.run(["git", "merge-base", "HEAD", "origin/main"], cwd=REPO,
                          capture_output=True, text=True).stdout.strip()
    if not base:
        return "", []
    # --no-renames, as CI's classify_change.py: a rename is listed by its new
    # path only, so moving a header under docs/ would list just the .md.
    changed = subprocess.run(["git", "diff", "--name-only", "--no-renames", base], cwd=REPO,
                             capture_output=True, text=True).stdout.split()
    return base, changed


def source_compat(python, base, changed):
    """tools/host/check_source_compat.py, when this branch changes what it reads.

    The check builds the last release's tree with this include/ in its place,
    so only include/ and the checker's own EXPECTED_BREAKS can change its
    result. #461 changed a detail:: signature an old test called, and only CI
    found it."""
    if not base:
        print("  (no merge-base with origin/main, so what this branch changes is unknown: "
              "fetch origin; CI's source-compat job is the only check)")
        return True
    inputs = [name for name in changed
              if name.startswith("include/") or name == "tools/host/check_source_compat.py"]
    if not inputs:
        print("  (neither include/ nor the checker changed -- CI's source-compat job still runs)")
        return True
    return step(f"check_source_compat.py ({len(inputs)} input(s) changed)",
                [python, "tools/host/check_source_compat.py"])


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
    report = subprocess.run([python, str(next((source_dir / "tools").rglob("clang_tidy_report.py"))),
                             "-p", str(build_dir), "--clang-tidy", tidy],
                            cwd=source_dir, capture_output=True, text=True, check=True, env=env).stdout
    lines = report.split("Distinct findings:", 1)[-1].splitlines()
    # Keyed as CI's baseline keys them: file, message and check, without the
    # line, which moves with any edit above a finding. A count per key, not a
    # set: two findings with the same message in one file are two findings.
    return clang_tidy_report.keyed(line.strip() for line in lines if "warning:" in line)


BASELINE = REPO / "tools" / "host" / "clang_tidy_baseline.txt"


def baseline_mismatch(before, after, base_baseline, head_baseline):
    """[(key, change here, change in the baseline)] for every key whose
    finding count this branch changes by a different amount than it changes
    the baseline.

    CI's clang-tidy job requires its findings to equal tools/host/clang_tidy_baseline.txt,
    key by key, and main passes it, so a branch passes when each key changes as
    much in the baseline as in the findings. A local clang-tidy of another
    version counts some keys differently, so this compares the two changes,
    never absolute counts. A finding whose message names what it found (`does
    not initialize these fields: next_, active_`) changes key when the code
    changes: CI then needs the old entry deleted and the new one added, and so
    does this (#740; per check, the hook passed what CI failed).

    A key this clang-tidy reports in neither tree is not compared: its check
    may not exist in this version, and its baseline change is CI's to judge.
    Nor is one that is gone here and was never in the baseline: CI does not
    report it, so there is no entry to delete (a check only a newer clang-tidy
    has, turned off in .clang-tidy)."""
    accepted_before, _ = clang_tidy_report.read_baseline(base_baseline)
    accepted_after, _ = clang_tidy_report.read_baseline(head_baseline)
    mismatched = []
    for key in sorted(set(before) | set(after) | set(accepted_before) | set(accepted_after)):
        if not (after[key] or accepted_before[key] or accepted_after[key]):
            continue
        found, accepted = after[key] - before[key], accepted_after[key] - accepted_before[key]
        if found != accepted and (before[key] or after[key]):
            mismatched.append((key, found, accepted))
    return mismatched


def clang_tidy_delta(python, base):
    tidy = find_clang_tidy()
    if tidy is None:
        print("  (no clang-tidy installed -- CI's clang-tidy job is the only check)")
        return True
    if not base:
        print("  (no merge-base with origin/main -- skipped)")
        return True
    started = time.monotonic()
    # Which binary ran is part of the result: two installed clang-tidys can
    # disagree about the same line, and the counts are only comparable within
    # one of them.
    print(f"  clang-tidy ({tidy}) over {base[:9]} and this tree ...", end="", flush=True)
    env = clean_env()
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
    TIMES.append((elapsed, "clang-tidy delta"))
    base_baseline = tool_file_at(base, BASELINE.name, REPO)
    head_baseline = BASELINE.read_text(encoding="utf-8")
    mismatched = baseline_mismatch(before, after, base_baseline, head_baseline)
    if mismatched:
        # A real difference is deterministic; run this tree once more so a
        # one-off difference is reported as such instead of blocking the push.
        again = tidy_findings(python, tidy, REPO, BUILD_ROOT / "tidy-head", env)
        if again != after:
            print(f" (first run: {sum(after.values())} findings, second: {sum(again.values())};"
                  f" clang-tidy output differed between two runs)", end="")
        after = again
        mismatched = baseline_mismatch(before, after, base_baseline, head_baseline)
    total_before, total_after = sum(before.values()), sum(after.values())
    if mismatched:
        print(f" FAILED ({elapsed:.0f}s): {total_before} -> {total_after} findings, and {len(mismatched)} "
              f"key(s) of {BASELINE.name} do not change with them, as CI's clang-tidy job requires")
        for key, found, accepted in mismatched:
            print(f"      | {found:+d} here, {accepted:+d} in the baseline: {key}")
        return False
    print(f" ok ({elapsed:.0f}s): {total_before} -> {total_after} findings, the baseline changed with them")
    return True


def compile_fail_cells():
    """[(cxx, std), ...] of every check_compile_fail.py run in ci.yml but the canary."""
    text = (REPO / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
    return re.findall(r"run: tools/host/check_compile_fail\.py --cxx (\S+) --std (\S+)\s*$", text, re.MULTILINE)


def compile_fail(python):
    """check_compile_fail.py with each compiler and standard CI uses (#740).

    A static_assert can be defeated by a constant-folding difference, and the
    diagnostic text differs between compilers, so one run proves less than
    CI's three. A compiler not found here is said so and left to CI."""
    cells = compile_fail_cells()
    if not cells:
        print("  FAILED: found no `check_compile_fail.py --cxx X --std Y` run in .github/workflows/ci.yml; "
              "update compile_fail_cells() in tools/pre_push.py to its layout")
        return False
    gcc = newest_gcc()
    for cxx, std in cells:
        local = gcc if cxx == "g++" else cxx
        if local is None or shutil.which(local) is None:
            print(f"  ({cxx} not found -- CI's check_compile_fail.py --cxx {cxx} --std {std} is the only run)")
            continue
        if not step(f"check_compile_fail.py --cxx {local} --std {std}",
                    [python, "tools/host/check_compile_fail.py", "--cxx", local, "--std", std]):
            return False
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
                   if not str(p.relative_to(REPO)).startswith(
                       ("tests/embedded/", "tests/compile_fail/", "examples/zephyr/", "examples/esp-idf/")))
    passed = True
    for cxx, std in cells:
        local = gcc if cxx == "g++" else cxx
        if local is None or shutil.which(local) is None:
            print(f"  ({cxx} not found -- CI's consumer-warnings / {cxx} is the only check)")
            continue
        command = [sys.executable, "-c", CONSUMER_WORKER, local, std, flags, *files]
        passed = step(f"{local} -std={std}: {len(files)} TUs", command) and passed
    return passed


# Compiles each TU with -fsyntax-only in parallel; prints the errors of every one that fails.
CONSUMER_WORKER = """
import concurrent.futures, os, subprocess, sys
cxx, std, flags, files = sys.argv[1], sys.argv[2], sys.argv[3].split(), sys.argv[4:]
def one(f):
    r = subprocess.run([cxx, f"-std={std}", "-fsyntax-only", "-Iinclude", "-Itests", "-Ifuzz",
                        *flags, "-Werror", f], capture_output=True, text=True)
    return f, r.returncode, r.stdout + r.stderr
with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
    failed = [(f, out) for f, code, out in pool.map(one, files) if code != 0]
for f, out in failed:
    print("FAIL", f)
    print("\\n".join(dict.fromkeys(line for line in out.splitlines() if "error:" in line)) or out)
sys.exit(1 if failed else 0)
"""


def qemu_toolchain_usable() -> bool:
    """Whether arm-none-eabi-g++ with picolibc, and qemu-system-arm, are here."""
    if shutil.which("arm-none-eabi-g++") is None or shutil.which("qemu-system-arm") is None:
        return False
    probe = subprocess.run(["arm-none-eabi-g++", "--specs=picolibc.specs", "-E", "-x", "c++", "-"],
                           input="", capture_output=True, text=True, check=False)
    return probe.returncode == 0


def workflow_job(workflow, name):
    """The text of job `name` in .github/workflows/`workflow`, or ""."""
    text = (REPO / ".github" / "workflows" / workflow).read_text(encoding="utf-8")
    start = text.find(f"\n  {name}:\n")
    if start < 0:
        return ""
    job = text[start + 1:]
    end = re.search(r"\n  [a-z][a-z0-9-]*:\n", job)
    return job[:end.start()] if end else job


def workflow_env(workflow, name, matrix=None):
    """A workflow `env:` value, a `>-` block joined into one line, with
    ${{ matrix.KEY }} replaced from `matrix`; "" when it is not there."""
    text = (REPO / ".github" / "workflows" / workflow).read_text(encoding="utf-8")
    # A `>-` block is the lines indented deeper than its key.
    block = re.search(rf"^( +){name}: >-\n((?:\1 +\S[^\n]*\n)+)", text, re.MULTILINE)
    line = re.search(rf"^ +{name}: ([^>\n][^\n]*)$", text, re.MULTILINE)
    value = " ".join(block.group(2).split()) if block else line.group(1).strip() if line else ""
    for key, item in (matrix or {}).items():
        value = value.replace(f"${{{{ matrix.{key} }}}}", str(item))
    return value


MIXED_WORKER = """
import pathlib, subprocess, sys
lib, app, out = sys.argv[1], sys.argv[2], pathlib.Path(sys.argv[3])
out.mkdir(parents=True, exist_ok=True)
for command in ([lib, "-std=c++17", "-O2", "-Iinclude", "-c", "tests/abi/intrusive_ptr_lib.cpp",
                 "-o", str(out / "lib.o")],
                [app, "-std=c++17", "-O2", "-Iinclude", "-c", "tests/abi/intrusive_ptr_main.cpp",
                 "-o", str(out / "main.o")],
                [app, str(out / "lib.o"), str(out / "main.o"), "-o", str(out / "mixed")],
                [str(out / "mixed")]):
    if subprocess.run(command).returncode != 0:
        print("FAIL", " ".join(command))
        sys.exit(1)
"""


def direct_compiles():
    """Each workflow command that compiles a tests/ source without CMake finds
    that source's quoted includes with the -I flags it passes. No compiler: most
    of those commands name one this machine lacks (big-endian, #912)."""
    failures, checked = [], 0
    for workflow in sorted((REPO / ".github" / "workflows").glob("*.yml")):
        text = workflow.read_text(encoding="utf-8").replace("\\\n", " ")
        for command in text.splitlines():
            directories = [REPO / flag for flag in re.findall(r"\s-I([\w./-]+)", command)]
            if not directories or command.lstrip().startswith("#"):
                continue
            named = [workflow_env(workflow.name, name) for name in re.findall(r"\$\{?(METL_\w+)", command)]
            sources = {word for word in [*named, *command.split()] if re.fullmatch(r"tests/[\w./-]+\.cpp", word)}
            for source in sorted(sources):
                checked += 1
                todo, seen = [REPO / source], set()
                while todo:
                    path = todo.pop()
                    seen.add(path)
                    for name in re.findall(r'^\s*#\s*include\s+"([^"]+)"', path.read_text(encoding="utf-8"), re.MULTILINE):
                        found = next((d / name for d in (path.parent, *directories) if (d / name).is_file()), None)
                        if found is None:
                            failures.append(f"{workflow.name}: {source} is compiled without the -I that finds "
                                            f'"{name}" ({path.relative_to(REPO)})')
                        elif found not in seen:
                            todo.append(found)
    if not checked:
        failures.append("no workflow command compiles a tests/ source; update direct_compiles() in tools/pre_push.py")
    for failure in failures:
        print(f"  FAILED: {failure}")
    if not failures:
        print(f"  includes of the {checked} tests/ sources that workflows compile directly ... ok")
    return not failures


def mixed_abi(python):
    """The `mixed-abi` job (#740): intrusive_ptr built by one compiler and used
    from the other, both ways, and each check_abi_tag.py run the job makes."""
    job = workflow_job("ci.yml", "mixed-abi")
    runs = re.findall(r"python3 tools/host/check_abi_tag\.py ([^\n]+)", job)
    if not runs or "intrusive_ptr_lib.cpp" not in job:
        print("  FAILED: could not read the check_abi_tag.py runs and the intrusive_ptr pair from the "
              "mixed-abi job in .github/workflows/ci.yml; update mixed_abi() in tools/pre_push.py")
        return False
    gcc, clang = newest_gcc(), shutil.which("clang++") and "clang++"
    if gcc and clang:
        for lib, app in ((gcc, clang), (clang, gcc)):
            if not step(f"intrusive_ptr built by {lib}, used from {app}",
                        [python, "-c", MIXED_WORKER, lib, app, str(BUILD_ROOT / "mixed-abi")]):
                return False
    else:
        print("  (GCC and Clang are not both here -- CI's mixed-abi pair is the only check)")
    for run in runs:
        argv = run.split()
        cxx = argv[argv.index("--cxx") + 1] if "--cxx" in argv else None
        local = gcc if cxx == "g++" else cxx
        if cxx and (local is None or shutil.which(local) is None):
            print(f"  ({cxx} not found -- CI's check_abi_tag.py {run} is the only run)")
            continue
        if cxx:
            argv[argv.index("--cxx") + 1] = local
        if not step(f"check_abi_tag.py {' '.join(argv)}", [python, "tools/host/check_abi_tag.py", *argv]):
            return False
    return True


def named_arm_compiler():
    """The compiler this machine was told to use: $METL_ARM_GXX, else
    `git config metl.armGxx`, which every worktree of the clone shares."""
    configured = subprocess.run(["git", "config", "--type=path", "--get", "metl.armGxx"], cwd=REPO,
                                capture_output=True, text=True).stdout.strip()
    return os.environ.get("METL_ARM_GXX") or configured


def arm_compiler():
    """(g++, nm) of an arm-none-eabi toolchain with C++ headers and newlib-nano,
    or None: the named one, else the one on PATH. Homebrew's arm-none-eabi-gcc
    has neither, and cannot build any of the probes."""
    gxx = named_arm_compiler() or shutil.which("arm-none-eabi-g++")
    if not gxx or not Path(gxx).is_file():
        return None
    specs = subprocess.run([gxx, "-print-file-name=nano.specs"], capture_output=True, text=True).stdout.strip()
    headers = subprocess.run([gxx, "-mcpu=cortex-m3", "-mthumb", "-x", "c++", "-fsyntax-only", "-"],
                             input="#include <cstddef>\n", capture_output=True, text=True)
    if specs == "nano.specs" or headers.returncode != 0:
        return None
    nm = Path(gxx).with_name(Path(gxx).name.replace("g++", "nm"))
    return (gxx, str(nm)) if nm.is_file() else None


def arm_cells():
    """[(cpu, lock_free, opposite)] from the handle-atomics matrix in ci.yml."""
    job = workflow_job("ci.yml", "handle-atomics")
    return re.findall(r"\{ cpu: (\S+), lock_free: (\d), opposite: (\d) \}", job)


def arm_core(gxx, nm, cpu, lock_free, opposite, out):
    """The deterministic checks of the invariants and handle-atomics jobs on
    one core; [] or the failures."""
    out.mkdir(parents=True, exist_ok=True)
    link = workflow_env("invariants.yml", "METL_LINK_FLAGS", {"cpu": cpu}).split()
    cap = workflow_env("ci.yml", "METL_CAP_FLAGS", {"cpu": cpu}).split()
    src = {name: workflow_env(workflow, name) for workflow, name in (
        ("invariants.yml", "METL_INVARIANT_PROBE_SRC"), ("invariants.yml", "METL_INVARIANT_API_PROBE_SRC"),
        ("invariants.yml", "METL_INVARIANT_CANARY_SRC"), ("ci.yml", "METL_LOCKFREE_CAP_SRC"),
        ("ci.yml", "METL_MMIO_WIDTH_SRC"))}
    job = workflow_job("ci.yml", "handle-atomics")
    cap_message = re.search(r'grep -q "([^"$]+)" opposite\.err', job)
    mmio_names = re.search(r"names=\(([^)]+)\)", job)
    mmio_message = re.search(r'grep -q "\$name ([^"]+)" mmio_wide\.err', job)
    if not (link and cap and all(src.values()) and cap_message and mmio_names and mmio_message):
        return [f"{cpu}: could not read the flags, sources and messages from invariants.yml and "
                "the handle-atomics job; update arm_core() in tools/pre_push.py"]

    def run(*command):
        return subprocess.run(list(command), cwd=REPO, capture_output=True, text=True)

    failures = []

    def must_pass(label, result):
        if result.returncode != 0:
            failures.append(f"{cpu}: {label}\n{(result.stdout + result.stderr).strip()[-1500:]}")

    def must_refuse(label, result, message):
        if result.returncode == 0:
            failures.append(f"{cpu}: {label} compiled; the gate is dead")
        elif message not in result.stderr:
            failures.append(f"{cpu}: {label} failed, but not on '{message}':\n{result.stderr.strip()[-1500:]}")

    must_pass("layout_probe.cpp", run(gxx, *link, "-fsyntax-only", "-Iinclude", "tests/embedded/layout_probe.cpp"))
    for name, elf in (("METL_INVARIANT_PROBE_SRC", "probe"), ("METL_INVARIANT_API_PROBE_SRC", "api_probe")):
        built = run(gxx, *link, "-Iinclude", src[name], "-o", str(out / f"{elf}.elf"))
        must_pass(f"link {src[name]}", built)
        if built.returncode == 0:
            must_pass(f"check_invariants.py {src[name]}",
                      run(sys.executable, "tools/target/check_invariants.py", "--nm", nm, str(out / f"{elf}.elf")))
    canary = run(gxx, *link, "-Iinclude", src["METL_INVARIANT_CANARY_SRC"], "-o", str(out / "canary.elf"))
    must_pass("link the canary", canary)
    if canary.returncode == 0:
        audit = run(sys.executable, "tools/target/check_invariants.py", "--nm", nm, str(out / "canary.elf"))
        if audit.returncode != 1:
            failures.append(f"{cpu}: the canary's audit exited {audit.returncode}, not 1 (violations found)")
    capability = [gxx, *cap, "-Iinclude", "-c", src["METL_LOCKFREE_CAP_SRC"], "-o", str(out / "capability.o")]
    must_pass(f"lock-free capability = {lock_free}", run(*capability, f"-DMETL_EXPECT_LOCK_FREE_HANDLE={lock_free}"))
    must_refuse(f"lock-free capability = {opposite}", run(*capability, f"-DMETL_EXPECT_LOCK_FREE_HANDLE={opposite}"),
                cap_message.group(1))
    mmio = [gxx, *cap, "-Iinclude", "-c", src["METL_MMIO_WIDTH_SRC"], "-o", str(out / "mmio.o")]
    must_pass("mmio control", run(*mmio))
    for form, name in enumerate(mmio_names.group(1).split(), 1):
        must_refuse(f"64-bit {name}", run(*mmio, f"-DMETL_MMIO_WIDE_FORM={form}"),
                    f"{name} {mmio_message.group(1)}")
    return failures


def arm_tests(gxx):
    """Every test and example compiled, not linked, for a core with compare-and-swap and one
    without, by the lists in tools/target/run_qemu_tests.py; [] or the failures. A test
    that used mpmc_queue on ARMv6-M was found only by CI (#855)."""
    texts = {rel: run_qemu_tests.source_files(rel)[0].read_text(encoding="utf-8") for rel in run_qemu_tests.discover()
             if rel not in run_qemu_tests.DENIED}

    def compile_one(cell):
        cpu, rel = cell
        gated = rel in run_qemu_tests.expected_build_failures({rel: texts[rel]}, cpu)
        result = subprocess.run([gxx, "-std=c++17", f"-mcpu={cpu}", "-mthumb", "-Os", "-fno-exceptions", "-fno-rtti",
                                 "-fsyntax-only", "-Iinclude", "-Itests", *map(str, run_qemu_tests.source_files(rel))],
                                cwd=REPO, capture_output=True, text=True)
        if gated and result.returncode == 0:
            return f"{cpu}: {rel} says `{run_qemu_tests.NEEDS_CAS_MARKER}`, but it builds"
        if gated and run_qemu_tests.CAPABILITY_GATE_TEXT in result.stderr:
            return None
        if result.returncode != 0:
            return f"{cpu}: {rel} does not build\n{result.stderr.strip()[:1500]}"
        return None

    cells = [(cpu, rel) for cpu in ("cortex-m0", "cortex-m3") for rel in texts]
    if not cells:
        return ["tools/target/run_qemu_tests.py discovered no tests"]
    with concurrent.futures.ThreadPoolExecutor(min(8, os.cpu_count() or 4)) as pool:
        return [failure for failure in pool.map(compile_one, cells) if failure]


def arm_checks():
    """The ARM checks that are not measurements (#740): each core's recorded
    layouts, the invariant probes' symbol audits and their canary, the
    lock-free capability both ways and the mmio word width, with the flags,
    sources and matrix read from the workflows. The budgets and instruction
    counts stay CI's: a local toolchain measures something else."""
    found = arm_compiler()
    if found is None:
        named = named_arm_compiler()
        if named:
            print(f"  FAILED: {named}, from METL_ARM_GXX or git config metl.armGxx, is missing or has no "
                  "C++ headers and newlib-nano")
            return False
        print("  (no arm-none-eabi-g++ with C++ headers and newlib-nano here; name one with "
              "`git config metl.armGxx <path>`)")
        NOT_CHECKED.append("the ARM probes and tests (no usable arm-none-eabi-g++)")
        return True
    gxx, nm = found
    cells = arm_cells()
    if not cells:
        print("  FAILED: could not read the cpu/lock_free/opposite matrix of the handle-atomics job "
              "in .github/workflows/ci.yml; update arm_cells() in tools/pre_push.py")
        return False
    started = time.monotonic()
    print(f"  ARM probes and tests ({gxx}, {len(cells)} cores) ...", end="", flush=True)
    with concurrent.futures.ThreadPoolExecutor(len(cells)) as pool:
        results = list(pool.map(lambda cell: arm_core(gxx, nm, *cell, BUILD_ROOT / "arm" / cell[0]), cells))
    failures = [failure for result in results for failure in result] + arm_tests(gxx)
    fences = subprocess.run([sys.executable, "tools/target/check_barriers.py", "--arm-gxx", gxx], cwd=REPO,
                            capture_output=True, text=True)
    if fences.returncode != 0:
        failures.append(fences.stderr.strip())
    for cpu in check_type_sizes.CPUS:
        sizes = subprocess.run([sys.executable, "tools/target/check_type_sizes.py", "--cxx", gxx, "--cpu", cpu,
                                "--skip-other-compiler"], cwd=REPO, capture_output=True, text=True)
        if sizes.returncode != 0:
            failures.append(sizes.stderr.strip())
        elif sizes.stdout.startswith("NOT CHECKED: ") and cpu == check_type_sizes.CPUS[0]:
            NOT_CHECKED.append("the flash of each type (" + sizes.stdout.removeprefix("NOT CHECKED: ").strip() + ")")
    elapsed = time.monotonic() - started
    TIMES.append((elapsed, "ARM probes and tests"))
    if failures:
        print(f" FAILED ({elapsed:.0f}s)")
        for failure in failures[:4]:
            print("\n".join("      | " + line for line in failure.splitlines()))
        return False
    print(f" ok ({elapsed:.0f}s)")
    return True


def docs_only(changed):
    """Whether CI classifies this change as documentation-only, so its builds
    are skipped: tools/repo/classify_change.py decides for both, so a path CI
    builds for is never skipped here. The source gates in step 2 have run by
    then -- check_docs reads the Markdown."""
    code, _ = classify_change.is_code("pull_request", changed)
    return not code


def self_tests(python):
    return steps([(tool.name, [python, str(tool), "--self-test"])
                  for tool in sorted((REPO / "tools").glob("*/*.py"))
                  if "--self-test" in tool.read_text(encoding="utf-8")])


def source_gates(python):
    return (steps([(gate[0], [python, *gate]) for gate in GATES]) and direct_compiles()
            and compile_fail(python))


def release_builds():
    werror = ["-DCMAKE_BUILD_TYPE=Release", "-DMETL_WARNINGS_AS_ERRORS=ON"]
    if not build_and_test("release-c++", "c++", werror):
        return False
    gcc = newest_gcc()
    if gcc is None:
        print("  (no GCC on PATH -- CI's release-werror / gcc is the only GCC check)")
        return True
    return build_and_test(f"release-{gcc}", gcc, werror)


def sanitizers(python):
    halt = sanitizer_env("c++")
    if halt is None:
        print("  FAILED: could not read UBSAN_OPTIONS and ASAN_OPTIONS from the sanitizers job in "
              ".github/workflows/ci.yml; update sanitizer_env() in tools/pre_push.py to its layout")
        return False
    options = ["-DCMAKE_BUILD_TYPE=Debug", "-DMETL_ENABLE_ASAN=ON", "-DMETL_ENABLE_UBSAN=ON",
               "-DMETL_WARNINGS_AS_ERRORS=ON"]
    return (build_and_test("sanitizers", "c++", options, test_env=halt)
            # Every METL_ASSERT a test trips is logged; the ratchet says how many each
            # header may still leave untripped (#364). Asserts are live in this build.
            and step("check_assert_trips.py", [python, "tools/host/check_assert_trips.py",
                                               "--build-dir", str(BUILD_ROOT / "sanitizers")])
            # METL_ASSERT stripped: what a misuse does when only METL_HARDEN is left.
            and build_and_test("sanitizers-hardening-none", "c++",
                               [*options, "-DCMAKE_CXX_FLAGS=-DMETL_HARDENING=0"], test_env=halt))


def without_exceptions():
    """The library's primary embedded configuration, on the host."""
    return build_and_test("no-exceptions", "c++", ["-DCMAKE_BUILD_TYPE=Debug", "-DMETL_WARNINGS_AS_ERRORS=ON",
                                                   "-DCMAKE_CXX_FLAGS=-fno-exceptions -fno-rtti"])


def mutants(python, base, changed):
    """The mutants of the headers and tests this branch changes.

    CI runs the whole set (ci.yml `mutants`). Locally, a mutant can only start
    surviving -- or stop applying, which is the anchor drift this step exists to
    catch before CI -- if its header, its own file or the test that kills it
    changed, so those are run. A change to the gate itself runs everything."""
    if not base:
        print("  (no merge-base with origin/main, so what this branch changes is unknown: "
              "fetch origin; CI runs every mutant)")
    everything = "tools/host/check_mutants.py" in changed
    selected = [m for m in check_mutants.MUTANTS
                if everything or check_mutants.selected_by_change(m, set(changed))]
    if not selected:
        if base:
            print("  (no mutated header or killing test changed -- CI runs all of them)")
        return True
    # The tree CI's `mutants` job builds: Debug, without -Werror. A mutant
    # is a behaviour change; one that only trips a warning (a variable left
    # unused by a deleted check) is still a mutant to kill, not a build error.
    build_dir = BUILD_ROOT / "mutants"
    command = [python, "tools/host/check_mutants.py", "--build-dir", str(build_dir)]
    # The qemu: mutants need the ARM toolchain with picolibc, and QEMU;
    # CI's qemu-conformance job runs them when they are not here. A
    # toolchain without picolibc.specs (Homebrew's) cannot build them.
    if not qemu_toolchain_usable():
        command += ["--skip-kinds", "qemu"]
        print("  (no ARM toolchain with picolibc, or no QEMU, here: the qemu: mutants are left to CI)")
        NOT_CHECKED.append("the qemu: mutants (no picolibc or no QEMU)")
    if not everything:
        command += ["--files", ",".join(changed)]
    return (step("mutants: configure", ["cmake", "-B", str(build_dir), "-S", str(REPO),
                                        "-DCMAKE_BUILD_TYPE=Debug", "-DMETL_INSTALL=OFF",
                                        f"-DCMAKE_CXX_FLAGS={check_mutants.UNREACHABLE_TRAPS}"])
            and step(f"check_mutants.py ({len(selected)} mutants)", command))


def coverage_floors(python):
    env = {}
    if shutil.which("xcrun"):
        profdata = subprocess.run(["xcrun", "-f", "llvm-profdata"], capture_output=True, text=True).stdout.strip()
        if profdata:
            env = {"PATH": f"{Path(profdata).parent}{os.pathsep}{os.environ.get('PATH', '')}"}
    return step("coverage.py", [python, "tools/host/coverage.py", "--build-root", str(BUILD_ROOT)], env=env)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--quick", action="store_true", help="self-tests and source gates only")
    args = parser.parse_args()
    sys.stdout.reconfigure(line_buffering=True)
    # The builds use every core. At a lower priority whatever else the machine is
    # doing gets the CPU first; an idle one builds as fast (20.1 s either way).
    if hasattr(os, "nice"):  # not on Windows
        os.nice(10)
    python = sys.executable

    print("pre-push: the CI checks that can run on this machine")
    problem = None if args.quick else untested_push()
    if problem:
        print(f"pre-push: FAILED before any check ran: {problem}")
        return 1
    if not run_stages((
            ("1. checker self-tests", lambda: self_tests(python)),
            ("2. source gates", lambda: source_gates(python)))):
        return 1
    if args.quick:
        print("pre-push: --quick, builds skipped")
        return 0
    base, changed = branch_changes()
    if docs_only(changed):
        print(f"pre-push: this branch changes only documentation ({len(changed)} file(s)), "
              "so the builds are skipped, here and in CI")
        return 0
    if not run_stages((
            ("2b. compile-only jobs: mixed ABI and the ARM probes", lambda: mixed_abi(python) and arm_checks()),
            ("2c. consumer warning flags", consumer_warnings),
            ("3. Release + -Werror builds", release_builds),
            ("4. ASan + UBSan, with every check and with METL_HARDENING 0", lambda: sanitizers(python)),
            ("4b. no exceptions, no RTTI", without_exceptions),
            ("5. mutation gate (mutants of the headers and tests this branch changes)",
             lambda: mutants(python, base, changed)),
            ("5b. source compatibility with the last release", lambda: source_compat(python, base, changed)),
            ("6. amalgamation",
             lambda: step("check_amalgamation.py", [python, "tools/host/check_amalgamation.py"])),
            ("7. clang-tidy delta against origin/main", lambda: clang_tidy_delta(python, base)),
            ("8. coverage floors", lambda: coverage_floors(python)))):
        return 1

    print("pre-push: all local checks passed (ARM budgets, QEMU, Zephyr and ESP-IDF run on CI)")
    for skipped in NOT_CHECKED:
        print(f"pre-push: NOT CHECKED here: {skipped}")
    return 0


def run_stages(stages):
    """Runs each (title, check) until one fails; whether all passed."""
    for title, check in stages:
        print(title)
        if not check():
            return False
    return True


if __name__ == "__main__":
    started = time.monotonic()
    try:
        sys.exit(main())
    finally:
        if TIMES:
            write_times(time.monotonic() - started)
