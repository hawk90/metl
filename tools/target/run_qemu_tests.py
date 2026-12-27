#!/usr/bin/env python3
"""Cross-compile METL's host test suite and examples/ for Cortex-M and run each
program under qemu-system-arm.

DENY-LIST, NOT ALLOW-LIST. A curated list of "embedded-appropriate checks"
would silently miss every type added afterwards -- the same failure mode
docs/SCOPE.md section 8 records for the invariant probe. Here every test runs
unless it is explicitly excluded below with a reason, so a new test gets target
execution by default and skipping one requires saying why.

Grading is on the METL_QEMU_EXIT line printed by the --wrap=main shim, not on
QEMU's exit status: semihosting SYS_EXIT does not bring this machine down, so
the emulator lingers after the program has finished and printed its result.
The sentinel therefore decides, and QEMU is killed as soon as it appears.

That is still strict, which is the part that matters: a test that genuinely
hangs never prints the line, and a crash never reaches it. No sentinel is a
failure -- a conformance gate that cannot tell a hang from a pass is not a
gate.

Before the suite, tests/embedded/qemu_canary.cpp -- one failing CHECK -- must
read as METL_QEMU_EXIT 1, or nothing runs: a shim or grading bug that turned
every exit into 0 would otherwise pass the whole suite. And a test named in
--expect-build-fail must fail on a capability static_assert (its text names
ARMv6-M), not on just any error.

--plan prints what this script WOULD run and exits, without a toolchain, a
QEMU or a build. It uses the same discovery and deny-list code as a real run.

Usage:
    tools/target/run_qemu_tests.py [--cpu cortex-m3] [--machine mps2-an385]
                            [--expect-build-fail a.cpp,b.cpp] [--plan]
                            [--only sync/lock_test.cpp,...]

--only runs just those tests, after the canary; tools/host/check_mutants.py uses it
for its qemu: gates. Exit status 3 means the toolchain or QEMU is missing, so
a caller can tell "not run" from "failed".
"""

import argparse
import concurrent.futures
import contextlib
import io
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import NamedTuple

REPO = Path(__file__).resolve().parents[2]
BUILD_DIR = REPO / "build-qemu-conformance"
SHIM = REPO / "tests" / "embedded" / "qemu_runner_shim.cpp"
CANARY = REPO / "tests" / "embedded" / "qemu_canary.cpp"
# Every capability static_assert names the core it is about. A test expected not
# to build must fail with this text -- any other error (a typo, a missing
# include) is a broken test, not the gate firing.
CAPABILITY_GATE_TEXT = "ARMv6-M (Cortex-M0/M0+)"
# A test that needs a lock-free compare-and-swap says so in its source with this
# line, and on a core without one (ARMv6-M) it is expected to fail on the gate.
# The test carries the fact, so adding one needs no edit to the CI matrix, which
# is where the list used to live and where #622's new test was left out of it.
NEEDS_CAS_MARKER = "// qemu: needs-cas"
NO_CAS_CPUS = {"cortex-m0", "cortex-m0plus", "cortex-m1"}
# The memory of the machine. The MPS2 boards have the same map; the micro:bit is a
# real Cortex-M0 with 16 KiB of RAM.
LINKER_SCRIPTS = {"microbit": REPO / "tests" / "embedded" / "microbit.ld"}
MPS2_LINKER_SCRIPT = REPO / "tests" / "embedded" / "mps2-an385.ld"
TIMEOUT_SECONDS = 20
# The emulated time counts instructions, 32 ns each. By default it follows the clock of
# this computer, so a busy moment here makes an interrupt late or a counter wrap unseen.
CLOCK = ["-icount", "shift=5,sleep=off"]
# The line terminator is part of the match: the log is read while QEMU writes
# it a character at a time, and "METL_QEMU_EXIT 7" may be the first half of 77.
SENTINEL = re.compile(r"^METL_QEMU_EXIT (\d+)\r?\n", re.MULTILINE)
# metl_test::skip_code in tests/metl_check.hpp.
SKIP_CODE = 77

# Deny-list: tests that cannot run freestanding, each with the reason.
DENIED = {
    "sync/spsc_queue_threaded_test.cpp": "needs <thread>; no OS scheduler on bare metal",
    "sync/atomic_handle_threaded_test.cpp": "needs <thread>",
    "sync/mpmc_queue_threaded_test.cpp": "needs <thread>",
    "sync/mpmc_queue_stall_threaded_test.cpp": "needs <thread>",
    "sync/spsc_byte_ring_threaded_test.cpp": "needs <thread>",
    "sync/size_hint_observer_threaded_test.cpp": "needs <thread>",
    "sync/queue_linearizability_test.cpp": "needs <thread>",
    "sync/once_flag_threaded_test.cpp": "needs <thread>",
    "containers/fixed_vector_asan_test.cpp": "forked death test; also assumes ASan",
    "core/assert_test.cpp": "setjmp/longjmp around an abort path; host-runtime specific",
    "memory/arena_throwing_ctor_test.cpp": "throws; needs -fexceptions",
    "memory/pool_sweep_test.cpp": "throws; needs -fexceptions",
    "vocab/expected_regression_test.cpp": "throws; needs -fexceptions",
    "conformance/conformance_throwing_test.cpp": "throws; needs -fexceptions",
    "containers/throwing_element_test.cpp": "throws; needs -fexceptions",
    "vocab/engaged_sweep_test.cpp": "throws; needs -fexceptions",
    "sync/queue_copy_sweep_test.cpp": "throws; needs -fexceptions",
    "vocab/callable_sweep_test.cpp": "throws; needs -fexceptions",
    "containers/invariant_sweep_test.cpp": "throws; needs -fexceptions",
    "containers/sequence_sweep_test.cpp": "throws; needs -fexceptions",
    "containers/reentrant_throw_test.cpp": "throws; needs -fexceptions",
    "sync/atomic_ref_test.cpp": "atomic_ref<8-byte> needs libatomic on ARMv7-M; see atomic_ref.hpp",
    "sync/init_order_test.cpp": "three translation units linked in a set order; this runner builds one file per test",
    "examples/sensor_pipeline.cpp": "needs <thread>",
}

# What does not fit the micro:bit's 16 KiB of RAM runs on an MPS2 board instead: the
# same ARMv6-M build, on a core that is not one.
TOO_LARGE_FOR_MICROBIT = {
    "conformance/conformance_std_questions_test.cpp": "compares with containers of std on the heap",
    "scenarios/radio_gateway_test.cpp": "keeps the state of 100 sensors, and the model does too",
}

# Tests allowed to report a skip (metl_test::skip_code), and the cores where
# they may. A skip anywhere else is a FAILURE: the interrupt tests are the only
# evidence irq_lock masks anything, and a core that should run them but skips
# them would otherwise turn that evidence into a quiet no-op.
EXPECTED_SELF_SKIP = {
    "sync/irq_lock_unprivileged_test.cpp": {"cortex-m0"},  # it has no unprivileged mode
    "control/firmware_irq_test.cpp": {"cortex-m0"},  # it uses the timers of the MPS2 boards
    # Its static_asserts -- each constructor noexcept exactly when what it builds
    # is -- are the target check: they compile under this -fno-exceptions build.
    # Only the runtime half throws, and it skips itself without exceptions.
    "core/conditional_noexcept_test.cpp": {"cortex-m0", "cortex-m3", "cortex-m4", "cortex-m7"},
}

# The `throws; needs -fexceptions` entries above deliberately `throw` to check
# what METL does when a USER's type throws. The freestanding build is
# -fno-exceptions (METL is a no-exception library), and enabling exceptions here
# would need unwind tables this target's linker script does not provide.
# Verifying exception-safety on a target that cannot do exceptions is not a
# meaningful check; the host build covers it.
#
# atomic_ref_test is a FINDING, not a workaround: metl::atomic_ref<T> for an
# 8-byte T lowers to __atomic_load_8/__atomic_store_8 on ARMv7-M, and bare-metal
# toolchains ship no libatomic, so it does not link. atomic_ref.hpp documents
# this. The test stays deny-listed until the header either constrains the size on
# such targets or the runner links a libatomic.


def cflags(cpu, machine="mps2-an385"):
    return [
        "--specs=picolibc.specs", "--oslib=semihost",
        "-std=c++17", f"-mcpu={cpu}", "-mthumb", "-Os",
        "-ffunction-sections", "-fdata-sections", "-fno-exceptions", "-fno-rtti",
        "-Wl,--gc-sections", "-Wl,--wrap=main", "-Wl,--wrap=_Exit",
        # libstdc++ is prebuilt WITH exceptions, so a few of its members
        # reference the ARM unwinder even though nothing here can throw
        # (-fno-exceptions). The unwinder then wants __exidx_start/__exidx_end,
        # which this linker script does not define. Defining them as an empty
        # range lets that unreachable code link; it can never run, because
        # unwinding requires a throw.
        #
        # Worth recording rather than hiding: the library itself does not drag
        # the unwinder in -- the `invariants` job fails the build on any
        # _Unwind_* symbol in the image. This is two TESTS pulling a libstdc++
        # facility that does.
        "-Wl,--defsym=__exidx_start=0", "-Wl,--defsym=__exidx_end=0",
        "-T", str(LINKER_SCRIPTS.get(machine, MPS2_LINKER_SCRIPT)),
        f"-I{REPO / 'include'}", f"-I{REPO / 'tests'}",
    ]


def discover():
    """Every test, named from tests/, and every example, named examples/<name>.cpp."""
    tests = REPO / "tests"
    names = [p.relative_to(tests).as_posix() for p in tests.rglob("*_test.cpp")]
    return sorted([name for name in names if not name.startswith("embedded/")]
                  + [p.relative_to(REPO).as_posix() for p in (REPO / "examples").glob("*.cpp")])


def source_files(rel):
    """The files of the program `rel`, the one with main() first. An example can have
    more of them in a folder of its name."""
    if not rel.startswith("examples/"):
        return [REPO / "tests" / rel]
    return [REPO / rel, *sorted((REPO / rel).with_suffix("").glob("*.cpp"))]


def expected_build_failures(texts, cpu):
    """The tests that must fail on the capability gate on `cpu`: on a core
    without compare-and-swap, every test whose source carries NEEDS_CAS_MARKER.
    `texts` maps each discovered test to its source."""
    if cpu not in NO_CAS_CPUS:
        return set()
    return {rel for rel, text in texts.items()
            if any(line.strip() == NEEDS_CAS_MARKER for line in text.splitlines())}


def unlisted_exception_tests(texts):
    """The tests that skip themselves without exceptions and that neither list
    above names: on the target their skip is a failure."""
    skips = re.compile(r'skip\("\w+",\s*"(?:needs exceptions|built without exceptions)"')
    return {rel for rel, text in texts.items()
            if skips.search(text) and rel not in DENIED and rel not in EXPECTED_SELF_SKIP}


def indented(text, limit):
    return "\n".join("      | " + line for line in text.splitlines()[:limit])


def run_one(elf, machine, log):
    """Run detached and poll for the sentinel rather than waiting for QEMU to exit.

    On this machine + libc combination semihosting SYS_EXIT does not bring QEMU
    down, so the sentinel decides and the timeout only matters when it never
    arrives. Returns the exit code the test reported, or None for no sentinel."""
    run_log = log.with_suffix(".log.run")
    with open(run_log, "w") as out:
        qemu = subprocess.Popen(
            ["qemu-system-arm", "-semihosting-config", "enable=on",
             "-monitor", "none", "-serial", "none", "-nographic",
             "-machine", f"{machine},accel=tcg", *CLOCK, "-kernel", str(elf)],
            stdout=out, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + TIMEOUT_SECONDS
        while time.monotonic() < deadline:
            if reported_code(run_log.read_text(errors="replace")) is not None \
                    or qemu.poll() is not None:
                break
            time.sleep(0.1)
        qemu.kill()
        qemu.wait()
    output = run_log.read_text(errors="replace")
    with open(log, "a") as full:
        full.write(output)
    return reported_code(output), output


def reported_code(output):
    """The status on the sentinel line, or None if no whole line is there yet."""
    match = SENTINEL.search(output)
    return int(match.group(1)) if match else None


def grade(rel, cpu, code):
    """(passed, self_skipped, failure_or_None) for a test that reported `code`."""
    if code == 0:
        return True, False, None
    if code == SKIP_CODE and cpu in EXPECTED_SELF_SKIP.get(rel, set()):
        return False, True, None
    if code == SKIP_CODE:
        return False, False, f"unexpected self-skip on {cpu}"
    if code is not None:
        return False, False, f"exit {code}"
    return False, False, "no exit line — hung or crashed before main returned"


def self_test():
    """The grading, without a toolchain or QEMU. The canary covers the shim."""
    failures = []
    # Semihosting writes a character at a time, and the log is polled while it
    # is written: "METL_QEMU_EXIT 7" can be on disk with the second 7 of 77
    # still to come. Only a whole line is a status.
    for text, want in (("METL_QEMU_BEGIN\nMETL_QEMU_EXIT 7", None),
                       ("METL_QEMU_EXIT 77\n", 77),
                       ("METL_QEMU_EXIT 0\r\n", 0),
                       ("METL_QEMU_BEGIN\n", None),
                       ("x METL_QEMU_EXIT 0\n", None)):
        got = reported_code(text)
        if got != want:
            failures.append(f"{text!r} read as {got}, want {want}")
    skipper = "sync/irq_lock_unprivileged_test.cpp"
    for rel, cpu, code, want in (
            ("any_test.cpp", "cortex-m3", 0, (True, False, False)),
            (skipper, "cortex-m0", SKIP_CODE, (False, True, False)),
            (skipper, "cortex-m3", SKIP_CODE, (False, False, True)),
            ("any_test.cpp", "cortex-m0", SKIP_CODE, (False, False, True)),
            ("any_test.cpp", "cortex-m3", 1, (False, False, True)),
            ("any_test.cpp", "cortex-m3", None, (False, False, True))):
        passed, skipped, failure = grade(rel, cpu, code)
        if (passed, skipped, failure is not None) != want:
            failures.append(f"{rel} on {cpu} reporting {code} graded "
                            f"{(passed, skipped, failure)}, want (passed, skipped, "
                            f"failed) = {want}")
    # Only a core without CAS expects the marked tests to fail; the marker must be
    # a line of its own, not a mention in a comment.
    texts = {"a_test.cpp": f"#include <x>\n{NEEDS_CAS_MARKER}\n",
             "b_test.cpp": "#include <x>\n",
             "c_test.cpp": f"// see `{NEEDS_CAS_MARKER}` in the runner\n"}
    for cpu, want in (("cortex-m0", {"a_test.cpp"}), ("cortex-m0plus", {"a_test.cpp"}),
                      ("cortex-m3", set()), ("cortex-m7", set())):
        got = expected_build_failures(texts, cpu)
        if got != want:
            failures.append(f"expected build failures on {cpu}: {sorted(got)}, want {sorted(want)}")
    # #804's new test reached CI before anyone listed it. First that the rule
    # bites, then that it holds for this tree.
    if unlisted_exception_tests({"n_test.cpp": 'return metl_test::skip("n_test", "needs exceptions");',
                                 "m_test.cpp": "int main() {}"}) != {"n_test.cpp"}:
        failures.append("an unlisted test that needs exceptions was not reported")
    tree = {rel: source_files(rel)[0].read_text(encoding="utf-8") for rel in discover()}
    for rel in sorted(unlisted_exception_tests(tree)):
        failures.append(f"{rel} skips itself without exceptions; add it to DENIED")
    # Several tests at once: the rows stay in order, whichever finishes first,
    # and a failure is reported by name; stopping leaves out what comes after it.
    delays = {"a": 0.05, "b": 0.0, "c": 0.02, "d": 0.0}

    def judged(name):
        time.sleep(delays[name])
        return Outcome("failed", "FAIL", failure=name) if name == "b" else Outcome("passed", name)

    for stop, want in ((False, ["a", "FAIL", "c", "d"]), (True, ["a", "FAIL"])):
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            rows = [outcome.row for outcome in run_all(list(delays), judged, 4, stop)]
        order = [line.split()[0] for line in printed.getvalue().splitlines()[2:]]
        if rows != want or order != list(delays)[:len(want)]:
            failures.append(f"four tests at once, stop={stop}: rows {rows} for {order}, want {want}")
    for rel in TOO_LARGE_FOR_MICROBIT:
        if rel not in tree or machine_for(rel, "microbit") != "mps2-an385" or machine_for(rel, "x") != "x":
            failures.append(f"TOO_LARGE_FOR_MICROBIT names {rel}, which is no test or runs on the wrong board")
    # An example is found, with every file it is made of.
    registry = [path.name for path in source_files("examples/driver_registry.cpp")]
    if "examples/driver_registry.cpp" not in tree or registry != ["driver_registry.cpp", "spi.cpp", "uart.cpp"]:
        failures.append(f"examples/driver_registry.cpp was not found with its files: {registry}")
    for failure in failures:
        print(f"self-test FAILED: {failure}", file=sys.stderr)
    if failures:
        return 1
    print("self-test passed: only a whole sentinel line is a status, a self-skip "
          "passes only where EXPECTED_SELF_SKIP allows it, and only a core without "
          "CAS expects the marked tests to fail to build")
    return 0


class Outcome(NamedTuple):
    """What one test did: its row in the table, and what to print under it."""
    kind: str  # a key of COUNTED
    row: str
    detail: str = ""
    failure: str = ""  # how the closing list names it, when it failed


# The kinds of Outcome, in the order of the closing summary, with their labels.
COUNTED = {
    "passed": "passed:       {}",
    "failed": "failed:       {}",
    "build-failed": "build-failed: {}",
    "xfail": "xfail-build:  {} (capability gate fired, as required)",
    "denied": "skipped:      {} (deny-listed, see the table above)",
    "self-skipped": "self-skipped: {} (the test reported nothing to check here)",
}


def build(sources, elf, cpu, machine):
    """(whether `sources` built into `elf`, the compiler's output)."""
    result = subprocess.run(["arm-none-eabi-g++", *cflags(cpu, machine), *map(str, sources), str(SHIM), "-o", str(elf)],
                            capture_output=True, text=True, cwd=REPO)
    return result.returncode == 0, result.stdout + result.stderr


def build_failure(rel, output, expected):
    """The Outcome of a test that did not build."""
    gate_fired = CAPABILITY_GATE_TEXT in output
    if expected and gate_fired:
        return Outcome("xfail", "XFAIL-BUILD  (capability gate fired, as required)")
    row = "BUILD-FAIL"
    if expected:
        row += "  (expected the capability gate, got another error)"
    elif gate_fired:
        row += (f"  (the capability gate fired, but the test does not say it needs it: add the "
                f"line `{NEEDS_CAS_MARKER}`)")
    # The diagnostic inline. Hiding it in an artifact means a red build tells
    # you only that something broke, not what.
    return Outcome("build-failed", row, indented(output, 20), rel)


def machine_for(rel, machine):
    """The board that runs `rel`: `machine`, unless the test does not fit it."""
    return "mps2-an385" if machine == "microbit" and rel in TOO_LARGE_FOR_MICROBIT else machine


def judge(rel, cpu, machine, expected_to_fail):
    """Builds and runs one test; its files are its own, so several run at once."""
    if rel in DENIED:
        return Outcome("denied", f"SKIP  ({DENIED[rel]})")
    machine = machine_for(rel, machine)
    elf = BUILD_DIR / (rel.replace("/", "_")[:-len(".cpp")] + ".elf")
    log = elf.with_suffix(".log")
    built, output = build(source_files(rel), elf, cpu, machine)
    log.write_text(output)
    if not built:
        return build_failure(rel, output, expected_to_fail)
    if expected_to_fail:
        # Same reasoning as the invariant canary: a gate that has stopped
        # rejecting is not a gate.
        return Outcome("failed", "FAIL  (built, but the capability gate should have rejected it)",
                       failure=f"{rel} (capability gate did not fire)")
    code, output = run_one(elf, machine, log)
    passed, self_skipped, failure = grade(rel, cpu, code)
    if passed:
        return Outcome("passed", "PASS")
    if self_skipped:
        # The test found nothing it can check on this core. Counted apart from passes so it cannot read as evidence.
        return Outcome("self-skipped", f"SKIP  (reported by the test, expected on {cpu})")
    # A failing exit, a self-skip where none is expected, or no sentinel at
    # all: hung inside the test, crashed, or never started.
    return Outcome("failed", f"FAIL  ({failure})", indented(output, 15), f"{rel} ({failure})")


def canary_problem(cpu, machine):
    """Why the runner cannot be trusted, or None: a test whose CHECK fails must
    be read as exit 1."""
    elf = BUILD_DIR / "canary.elf"
    built, output = build([CANARY], elf, cpu, machine)
    if not built:
        return "the runner's canary did not build:\n" + indented(output, 20)
    code, output = run_one(elf, machine, elf.with_suffix(".log"))
    if code != 1:
        return (f"the canary's CHECK fails, so it must report METL_QEMU_EXIT 1; the runner read "
                f"{code}. Nothing below would mean anything.\n" + indented(output, 15))
    return None


def undiscovered(sources, expect_fail, only):
    """What names a test discovery did not find.

    A typo in --expect-build-fail matches nothing: the real test builds and
    passes, and the capability gate it was meant to assert goes unchecked. An
    entry of the deny-list left behind after a rename excludes nothing, and the
    reason it records stops being true without saying so."""
    known = set(sources)
    problems = [f"--expect-build-fail names '{name}', which discovery did not find"
                for name in sorted(expect_fail - known)]
    problems += [f"the deny-list names '{name}', which discovery did not find"
                 for name in sorted(set(DENIED) - known)]
    unknown = [name for name in only if name not in known or name in DENIED]
    if unknown and not problems:
        problems.append(f"--only names {unknown}, which discovery did not find or the deny-list excludes")
    return problems


def print_plan(sources, cpu, machine, expect_fail):
    denied = sum(1 for name in sources if name in DENIED)
    xfail = sum(1 for name in sources if name in expect_fail and name not in DENIED)
    print(f"cpu:          {cpu}")
    print(f"discovered:   {len(sources)}")
    print(f"deny-listed:  {denied}")
    print(f"xfail-build:  {xfail}")
    moved = sum(1 for name in sources if machine_for(name, machine) != machine)
    print(f"other board:  {moved}")
    print(f"would-run:    {len(sources) - denied - xfail}")


def run_all(sources, judged, jobs, stop_on_first_failure):
    """[Outcome] of `judged(name)` for each source, `jobs` at a time, each row
    printed in the order of `sources`."""
    print(f"{'test':<52} result")
    print(f"{'----':<52} ------")
    outcomes = []
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        running = [pool.submit(judged, name) for name in sources]
        for name, future in zip(sources, running):
            outcome = future.result()
            outcomes.append(outcome)
            print(f"{name:<52} {outcome.row}")
            if outcome.detail:
                print(outcome.detail)
            if outcome.failure and stop_on_first_failure:
                pool.shutdown(cancel_futures=True)
                break
    return outcomes


def print_summary(outcomes):
    print()
    print("=" * 62)
    for kind, label in COUNTED.items():
        print("  " + label.format(sum(1 for outcome in outcomes if outcome.kind == kind)))
    print("=" * 62)
    for kind, title in (("build-failed", f"Build failures (compiler output is in {BUILD_DIR}/*.log):"),
                        ("failed", "Run failures:")):
        names = [outcome.failure for outcome in outcomes if outcome.kind == kind]
        if names:
            print("\n" + "\n".join([title, *(f"  - {name}" for name in names)]))


def parse_arguments():
    def names(text):
        return [name for name in text.split(",") if name]

    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cpu", default="cortex-m3")
    parser.add_argument("--machine", default="mps2-an385")
    parser.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 2,
                        help="tests to build and run at once (default: one per CPU)")
    parser.add_argument("--stop-on-first-failure", action="store_true")
    # Comma-separated tests that MUST fail to compile on this target, because a
    # capability gate should reject them. Asserted, not tolerated: if one of
    # them builds, the gate has silently stopped working and that is a failure.
    parser.add_argument("--expect-build-fail", type=names, default=[])
    parser.add_argument("--plan", action="store_true")
    parser.add_argument("--only", type=names, default=[],
                        help="comma-separated tests (as discovery names them) to run instead of all")
    parser.add_argument("--self-test", action="store_true",
                        help="check the grading without a toolchain or QEMU")
    return parser.parse_args()


def main():
    args = parse_arguments()
    if args.self_test:
        return self_test()
    sys.stdout.reconfigure(line_buffering=True)

    sources = discover()
    expect_fail = set(args.expect_build_fail) | expected_build_failures(
        {rel: source_files(rel)[0].read_text(errors="replace") for rel in sources}, args.cpu)
    problems = undiscovered(sources, expect_fail, args.only)
    for problem in problems:
        print(f"::error::{problem}", file=sys.stderr)
    if problems:
        return 2
    if args.only:
        sources = [name for name in sources if name in args.only]
    if args.plan:
        print_plan(sources, args.cpu, args.machine, expect_fail)
        return 0

    missing = [tool for tool in ("arm-none-eabi-g++", "qemu-system-arm") if shutil.which(tool) is None]
    if missing:
        print(f"::error::{', '.join(missing)} not found: nothing was built or run", file=sys.stderr)
        return 3

    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    problem = canary_problem(args.cpu, args.machine)
    if problem:
        print(f"::error::{problem}")
        return 1
    print("canary: a failing CHECK reads as exit 1, as it must\n")
    outcomes = run_all(sources, lambda name: judge(name, args.cpu, args.machine, name in expect_fail),
                       args.jobs, args.stop_on_first_failure)
    print_summary(outcomes)
    return 1 if any(outcome.failure for outcome in outcomes) else 0


if __name__ == "__main__":
    sys.exit(main())
