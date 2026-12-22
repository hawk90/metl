#!/usr/bin/env python3
"""Cross-compile METL's host test suite for Cortex-M and run each test under
qemu-system-arm.

Why this exists: METL's differentiator is that it is provably usable on bare
metal, but until now the only thing executed on an MCU was one smoke program
covering seven headers. Everything else was compile-and-link only. This runs
the real tests on the real (emulated) target.

DENY-LIST, NOT ALLOW-LIST. A curated list of "embedded-appropriate checks"
would silently miss every type added afterwards -- the same failure mode
docs/SCOPE.md section 8 records for the invariant probe. Here every test runs
unless it is explicitly excluded below with a reason, so a new test gets target
execution by default and skipping one requires saying why.

Grading is on the METL_QEMU_EXIT line printed by the --wrap=main shim, not on
QEMU's exit status: semihosting SYS_EXIT does not bring this machine down, so
the emulator lingers after the program has finished and printed its result.
(The first run of this job proved it by "timing out" on every test, including
trivial ones, purely because the grading checked the timeout before the
sentinel.) The sentinel therefore decides, and QEMU is killed as soon as it
appears.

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
QEMU or a build. It exists so the count in README.md can be checked instead of
retyped: that figure is derived from a glob, it went stale by five without
anything noticing, and tools/check_docs.py D7 now reads it from here. The
discovery and deny-list logic is the same code path in both modes, so --plan
cannot drift from what a real run does.

Usage:
    tools/run_qemu_tests.py [--cpu cortex-m3] [--machine mps2-an385]
                            [--expect-build-fail a.cpp,b.cpp] [--plan]
                            [--only sync/lock_test.cpp,...]

--only runs just those tests, after the canary; tools/check_mutants.py uses it
for its qemu: gates. Exit status 3 means the toolchain or QEMU is missing, so
a caller can tell "not run" from "failed".
"""

import argparse
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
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
LINKER_SCRIPT = REPO / "tests" / "embedded" / "mps2-an385.ld"
TIMEOUT_SECONDS = 20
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
}

# Tests allowed to report a skip (metl_test::skip_code), and the cores where
# they may. A skip anywhere else is a FAILURE: the interrupt tests are the only
# evidence irq_lock masks anything, and a core that should run them but skips
# them would otherwise turn that evidence into a quiet no-op.
EXPECTED_SELF_SKIP = {
    "sync/irq_masking_test.cpp": {"cortex-m0"},        # ARMv6-M has no VTOR
    "sync/tick_extender_irq_test.cpp": {"cortex-m0"},  # same
    "sync/once_flag_irq_test.cpp": {"cortex-m0"},       # same
    "sync/irq_lock_unprivileged_test.cpp": {"cortex-m0"},  # same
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


def cflags(cpu):
    return [
        "--specs=picolibc.specs", "--oslib=semihost",
        "-std=c++17", f"-mcpu={cpu}", "-mthumb", "-Os",
        "-ffunction-sections", "-fdata-sections", "-fno-exceptions", "-fno-rtti",
        "-Wl,--gc-sections", "-Wl,--wrap=main",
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
        "-T", str(LINKER_SCRIPT),
        f"-I{REPO / 'include'}", f"-I{REPO / 'tests'}",
    ]


def discover():
    tests = REPO / "tests"
    return sorted(p.relative_to(tests).as_posix() for p in tests.rglob("*_test.cpp")
                  if not p.relative_to(tests).as_posix().startswith("embedded/"))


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
             "-machine", f"{machine},accel=tcg", "-kernel", str(elf)],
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
    skipper = "sync/irq_masking_test.cpp"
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
    tree = {rel: (REPO / "tests" / rel).read_text(encoding="utf-8") for rel in discover()}
    for rel in sorted(unlisted_exception_tests(tree)):
        failures.append(f"{rel} skips itself without exceptions; add it to DENIED")
    for failure in failures:
        print(f"self-test FAILED: {failure}", file=sys.stderr)
    if failures:
        return 1
    print("self-test passed: only a whole sentinel line is a status, a self-skip "
          "passes only where EXPECTED_SELF_SKIP allows it, and only a core without "
          "CAS expects the marked tests to fail to build")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cpu", default="cortex-m3")
    parser.add_argument("--machine", default="mps2-an385")
    parser.add_argument("--stop-on-first-failure", action="store_true")
    # Comma-separated tests that MUST fail to compile on this target, because a
    # capability gate should reject them. Asserted, not tolerated: if one of
    # them builds, the gate has silently stopped working and that is a failure.
    parser.add_argument("--expect-build-fail", default="")
    parser.add_argument("--plan", action="store_true")
    parser.add_argument("--only", default="",
                        help="comma-separated tests (as discovery names them) to run instead of all")
    parser.add_argument("--self-test", action="store_true",
                        help="check the grading without a toolchain or QEMU")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    sys.stdout.reconfigure(line_buffering=True)

    sources = discover()
    expect_fail = {name for name in args.expect_build_fail.split(",") if name}
    expect_fail |= expected_build_failures(
        {rel: (REPO / "tests" / rel).read_text(errors="replace") for rel in sources}, args.cpu)

    # Every --expect-build-fail entry must name a test that discovery actually
    # found. A typo there is invisible otherwise: the misspelled entry matches
    # nothing, the real test builds and passes, and the job stays green while
    # the capability gate it was meant to assert goes unchecked.
    #
    # The deny-list is checked the same way, for the same reason from the other
    # direction: an entry left behind after a test is renamed or deleted
    # excludes nothing, and the reason it records stops being true without
    # saying so.
    stale = False
    for want in sorted(expect_fail - set(sources)):
        print(f"::error::--expect-build-fail names '{want}', which discovery did not find",
              file=sys.stderr)
        stale = True
    for path in sorted(set(DENIED) - set(sources)):
        print(f"::error::the deny-list names '{path}', which discovery did not find",
              file=sys.stderr)
        stale = True
    if stale:
        return 2

    if args.only:
        wanted = [name for name in args.only.split(",") if name]
        unknown = [name for name in wanted if name not in sources or name in DENIED]
        if unknown:
            print(f"::error::--only names {unknown}, which discovery did not find or the deny-list "
                  f"excludes", file=sys.stderr)
            return 2
        sources = [name for name in sources if name in wanted]

    if args.plan:
        denied = sum(1 for s in sources if s in DENIED)
        xfail = sum(1 for s in sources if s not in DENIED and s in expect_fail)
        print(f"cpu:          {args.cpu}")
        print(f"discovered:   {len(sources)}")
        print(f"deny-listed:  {denied}")
        print(f"xfail-build:  {xfail}")
        print(f"would-run:    {len(sources) - denied - xfail}")
        return 0

    missing = [tool for tool in ("arm-none-eabi-g++", "qemu-system-arm") if shutil.which(tool) is None]
    if missing:
        print(f"::error::{', '.join(missing)} not found: nothing was built or run", file=sys.stderr)
        return 3

    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    flags = cflags(args.cpu)

    # Negative control first: a test whose CHECK fails must be read as exit 1.
    canary = BUILD_DIR / "canary.elf"
    build = subprocess.run(["arm-none-eabi-g++", *flags, str(CANARY), str(SHIM), "-o", str(canary)],
                           capture_output=True, text=True, cwd=REPO)
    if build.returncode != 0:
        print("::error::the runner's canary did not build:")
        print(indented(build.stdout + build.stderr, 20))
        return 1
    code, output = run_one(canary, args.machine, canary.with_suffix(".log"))
    if code != 1:
        print(f"::error::the canary's CHECK fails, so it must report METL_QEMU_EXIT 1; "
              f"the runner read {code}. Nothing below would mean anything.")
        print(indented(output, 15))
        return 1
    print("canary: a failing CHECK reads as exit 1, as it must")
    print()
    passed = skipped = runtime_skipped = xfailed = 0
    failures, build_failures = [], []

    print(f"{'test':<52} result")
    print(f"{'----':<52} ------")
    for rel in sources:
        if rel in DENIED:
            print(f"{rel:<52} SKIP  ({DENIED[rel]})")
            skipped += 1
            continue

        elf = BUILD_DIR / (rel.replace("/", "_")[:-len(".cpp")] + ".elf")
        log = elf.with_suffix(".log")
        build = subprocess.run(["arm-none-eabi-g++", *flags, f"tests/{rel}", str(SHIM),
                                "-o", str(elf)], capture_output=True, text=True, cwd=REPO)
        log.write_text(build.stdout + build.stderr)

        if build.returncode != 0:
            if rel in expect_fail and CAPABILITY_GATE_TEXT in build.stdout + build.stderr:
                # The capability gate fired, which is the point of the gate.
                print(f"{rel:<52} XFAIL-BUILD  (capability gate fired, as required)")
                xfailed += 1
                continue
            if rel in expect_fail:
                print(f"{rel:<52} BUILD-FAIL  (expected the capability gate, "
                      f"got another error)")
            elif CAPABILITY_GATE_TEXT in build.stdout + build.stderr:
                print(f"{rel:<52} BUILD-FAIL  (the capability gate fired, but the test does "
                      f"not say it needs it: add the line `{NEEDS_CAS_MARKER}`)")
            else:
                print(f"{rel:<52} BUILD-FAIL")
            # Print the diagnostic inline. Hiding it in an artifact means a red
            # build tells you only that something broke, not what.
            print(indented(build.stdout + build.stderr, 20))
            build_failures.append(rel)
            if args.stop_on_first_failure:
                break
            continue

        if rel in expect_fail:
            # It built on a target where the capability is absent. Same reasoning
            # as the invariant canary: a gate that has stopped rejecting is not a
            # gate.
            print(f"{rel:<52} FAIL  (built, but the capability gate should have rejected it)")
            failures.append(f"{rel} (capability gate did not fire)")
            if args.stop_on_first_failure:
                break
            continue

        code, output = run_one(elf, args.machine, log)
        ok, self_skipped, failure = grade(rel, args.cpu, code)
        if ok:
            print(f"{rel:<52} PASS")
            passed += 1
        elif self_skipped:
            # The test found nothing it can check on this core (no VTOR on
            # ARMv6-M). Counted apart from passes so it cannot read as evidence.
            print(f"{rel:<52} SKIP  (reported by the test, expected on {args.cpu})")
            runtime_skipped += 1
        else:
            # A failing exit, a self-skip where none is expected, or no
            # sentinel at all: hung inside the test, crashed, or never started.
            print(f"{rel:<52} FAIL  ({failure})")
            print(indented(output, 15))
            failures.append(f"{rel} ({failure})")
        if args.stop_on_first_failure and failures:
            break

    print()
    print("=" * 62)
    print(f"  passed:       {passed}")
    print(f"  failed:       {len(failures)}")
    print(f"  build-failed: {len(build_failures)}")
    print(f"  xfail-build:  {xfailed} (capability gate fired, as required)")
    print(f"  skipped:      {skipped} (deny-listed, see the table above)")
    print(f"  self-skipped: {runtime_skipped} (the test reported nothing to check here)")
    print("=" * 62)
    if build_failures:
        print(f"\nBuild failures (compiler output is in {BUILD_DIR}/*.log):")
        for name in build_failures:
            print(f"  - {name}")
    if failures:
        print("\nRun failures:")
        for name in failures:
            print(f"  - {name}")
    return 1 if failures or build_failures else 0


if __name__ == "__main__":
    sys.exit(main())
