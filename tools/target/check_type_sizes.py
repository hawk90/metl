#!/usr/bin/env python3
"""The flash of each METL type alone, against its recorded size (#917).

tools/target/check_size.py gates one program that uses many types together. It says
that something grew, not what, and it leaves most headers out. Here each block of
tests/embedded/type_size_probe.cpp is compiled by itself, and the code and constants
of its object must be exactly what tools/target/type_sizes.txt says. A larger object
fails; a smaller one fails as well, so that the record follows.

Every public header needs a block, except the SUPPORT headers
(tools/common/header_facts.py). A core that cannot build a type has "-" in the record,
and then the build must stop at that type's capability assertion.

__LINE__ is fixed while compiling: a check passes it to the assert handler, and on
Cortex-M0 the code for a number depends on the number. Without that, a comment added
to a header would change sizes.

Calls into libgcc and libc are not counted: the object is not linked.

The record holds what GCC MEASURED_WITH produces, CI's compiler. Another version gives
other sizes; with --skip-other-compiler, which the pre-push hook passes, the tool then
says so and checks nothing.

Usage:
    tools/target/check_type_sizes.py --cpu cortex-m3
    tools/target/check_type_sizes.py --cpu cortex-m0 --update   # write the record
    tools/target/check_type_sizes.py --cpu cortex-m3 --variants fixed_vector optional
    tools/target/check_type_sizes.py --self-test

--variants prints the sizes with the default checks, without their text, and without
the checks; nothing is gated on those.
"""

import argparse
import concurrent.futures
import os
import pathlib
import re
import subprocess
import sys
import tempfile

import check_size  # same directory: reads the object file
from run_qemu_tests import CAPABILITY_GATE_TEXT  # same directory

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "common"))
from common import public_headers
from header_facts import SUPPORT

REPO = pathlib.Path(__file__).resolve().parents[2]
PROBE = "tests/embedded/type_size_probe.cpp"
RECORD = REPO / "tools/target/type_sizes.txt"
CPUS = ("cortex-m0", "cortex-m3")
MEASURED_WITH = "14.2.1"
BLOCK = re.compile(r"^#(?:el)?if defined\(METL_SIZE_(\w+)\)$", re.M)
NOT_ON_THIS_CORE = "-"

FLAGS = ("-std=c++17", "-mthumb", "-Os", "-fno-exceptions", "-fno-rtti", "-D__LINE__=1000", "-Iinclude")
VARIANTS = (("default", ()), ("without strings", ("-DMETL_ASSERT_STRINGS=0",)),
            ("without checks", ("-DMETL_HARDENING=0",)))

HEADER_LINES = """\
# Flash in bytes, code and constants, of each block of tests/embedded/type_size_probe.cpp.
# Written by: tools/target/check_type_sizes.py --cpu <cpu> --update
# "-": the core has no compare-and-swap, so the type does not build there.
"""


def block_of(header):
    return header.removesuffix(".hpp").replace("/", "_")


def coverage_errors(blocks, headers, support):
    """A public header without a block, and a block that is no such header's."""
    wanted = {block_of(header): header for header in headers if header not in support}
    errors = [f"{wanted[name]} has no block in {PROBE}. Add one that does what a program typically "
              f"does with it" for name in sorted(set(wanted) - set(blocks))]
    errors += [f"{PROBE} has a block {name}, but there is no such public header"
               for name in sorted(set(blocks) - set(wanted))]
    errors += [f"{PROBE} has two blocks {name}" for name in sorted({b for b in blocks if blocks.count(b) > 1})]
    return errors


def read_record(text):
    """{name: {cpu: bytes or "-"}}."""
    record = {}
    for line in text.splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        name, *values = line.split()
        if len(values) != len(CPUS) or name in record:
            raise ValueError(f"{RECORD.name}: a line needs one name and {len(CPUS)} sizes, once: {line!r}")
        record[name] = {cpu: value if value == NOT_ON_THIS_CORE else int(value)
                        for cpu, value in zip(CPUS, values)}
    return record


def write_record(record):
    width = max(len(name) for name in record)
    lines = [f"{'#':{width}} " + " ".join(f"{cpu:>9}" for cpu in CPUS)]
    lines += [f"{name:{width}} " + " ".join(f"{sizes.get(cpu, 0):>9}" for cpu in CPUS)
              for name, sizes in sorted(record.items())]
    return HEADER_LINES + "\n".join(lines) + "\n"


def measure(cxx, cpu, name, directory, extra=()):
    """The size of one block; "-" when it stops at the capability assertion."""
    obj = pathlib.Path(directory) / f"{name}.o"
    result = subprocess.run([cxx, f"-mcpu={cpu}", *FLAGS, *extra, f"-DMETL_SIZE_{name}", "-c", PROBE,
                             "-o", str(obj)], capture_output=True, text=True, cwd=REPO)
    if result.returncode != 0:
        errors = [line for line in result.stderr.splitlines() if "error:" in line]
        if CAPABILITY_GATE_TEXT in result.stderr:
            return NOT_ON_THIS_CORE
        raise RuntimeError(f"{name} does not build for {cpu}: {(errors or [result.stderr.strip()])[0]}")
    classes = check_size.measure(obj, linked=False)["classes"]
    if classes["code"] == 0:
        raise RuntimeError(f"{name} compiled to no code, so there is nothing to measure")
    return classes["code"] + classes["const"]


def measure_all(cxx, cpu, names, extra=()):
    with tempfile.TemporaryDirectory() as directory, \
         concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        return dict(zip(names, pool.map(lambda name: measure(cxx, cpu, name, directory, extra), names)))


def size_errors(measured, record, cpu):
    errors = []
    for name, size in measured.items():
        want = record.get(name, {}).get(cpu)
        if want is None:
            errors.append(f"{name} has no recorded size for {cpu}; it is {size}. Run with --update")
        elif NOT_ON_THIS_CORE in (size, want) and size != want:
            errors.append(f"{name} on {cpu}: recorded {want}, but it is {size} "
                          f"(\"-\" is a type that this core cannot build)")
        elif size != want:
            what = "grew. If that is meant, say why in the commit and" if size > want else "shrank:"
            errors.append(f"{name} on {cpu} is {size} bytes, recorded {want} ({size - want:+d}). It {what} "
                          f"run tools/target/check_type_sizes.py --cpu {cpu} --update")
    errors += [f"{RECORD.name} lists {name}, which has no block" for name in sorted(set(record) - set(measured))]
    return errors


def self_test():
    failures = []

    def expect(label, errors, *words):
        if len(errors) != 1 or not all(word in errors[0] for word in words):
            failures.append(f"{label}: wanted one error with {words}, got {errors}")

    headers = ["a.hpp", "coro/b.hpp", "macros.hpp"]
    support = {"macros.hpp": "reason"}
    if coverage_errors(["a", "coro_b"], headers, support):
        failures.append("a complete probe was rejected")
    expect("a header without a block", coverage_errors(["a"], headers, support), "coro/b.hpp")
    expect("a block without a header", coverage_errors(["a", "coro_b", "gone"], headers, support), "gone")
    expect("a block twice", coverage_errors(["a", "a", "coro_b"], headers, support), "two blocks a")

    record = {"a": {"cortex-m0": 10, "cortex-m3": 8}, "b": {"cortex-m0": "-", "cortex-m3": 4}}
    if read_record(write_record(record)) != record:
        failures.append("the record does not survive being written and read")
    if size_errors({"a": 8, "b": 4}, record, "cortex-m3"):
        failures.append("the recorded sizes were rejected")
    expect("one byte more", size_errors({"a": 9, "b": 4}, record, "cortex-m3"), "a on", "+1", "grew")
    expect("one byte less", size_errors({"a": 7, "b": 4}, record, "cortex-m3"), "a on", "-1", "shrank")
    expect("a type that now builds", size_errors({"a": 10, "b": 6}, record, "cortex-m0"), "b on")
    expect("a type that no longer builds", size_errors({"a": "-", "b": 4}, record, "cortex-m3"), "a on")
    expect("no recorded size", size_errors({"a": 8, "b": 4, "c": 1}, record, "cortex-m3"), "c has no")
    expect("a size without a block", size_errors({"a": 8}, record, "cortex-m3"), "lists b")
    for bad in ("a 1", "a 1 2 3", "a 1 2\na 1 2", "a 1 x"):
        try:
            read_record(bad)
            failures.append(f"the record {bad!r} was accepted")
        except ValueError:
            pass
    for failure in failures:
        print(f"self-test: {failure}", file=sys.stderr)
    print("check_type_sizes self-test " + ("FAILED" if failures else "OK"))
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cxx", default="arm-none-eabi-g++")
    parser.add_argument("--cpu", choices=CPUS)
    parser.add_argument("--update", action="store_true", help="write the measured sizes to the record")
    parser.add_argument("--variants", nargs="+", metavar="NAME", help="print these blocks' sizes per configuration")
    parser.add_argument("--skip-other-compiler", action="store_true",
                        help=f"check nothing when the compiler is not GCC {MEASURED_WITH}")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    if not args.cpu:
        parser.error("--cpu is required")

    if args.skip_other_compiler:
        version = subprocess.run([args.cxx, "-dumpfullversion"], capture_output=True, text=True).stdout.strip()
        if version != MEASURED_WITH:
            print(f"NOT CHECKED: {args.cxx} is GCC {version or '?'}, the sizes are GCC {MEASURED_WITH}'s")
            return 0

    blocks = BLOCK.findall((REPO / PROBE).read_text(encoding="utf-8"))
    errors = coverage_errors(blocks, public_headers(REPO), SUPPORT)
    try:
        if args.variants:
            columns = [measure_all(args.cxx, args.cpu, args.variants, extra) for _, extra in VARIANTS]
            print(f"{'':24}" + "".join(f"{label:>17}" for label, _ in VARIANTS))
            for name in args.variants:
                print(f"{name:24}" + "".join(f"{column[name]:>17}" for column in columns))
            return 0
        measured = measure_all(args.cxx, args.cpu, blocks)
        record = read_record(RECORD.read_text(encoding="utf-8")) if RECORD.exists() else {}
    except (OSError, RuntimeError, ValueError) as error:
        print(f"::error::{error}", file=sys.stderr)
        return 2
    if args.update and not errors:
        RECORD.write_text(write_record({name: {**record.get(name, {}), args.cpu: size}
                                        for name, size in measured.items()}), encoding="utf-8")
        print(f"wrote {len(measured)} sizes for {args.cpu} to {RECORD.relative_to(REPO)}")
        return 0
    errors += size_errors(measured, record, args.cpu)
    for error in errors:
        print(f"::error::{error}", file=sys.stderr)
    if not errors:
        print(f"{len(measured)} types on {args.cpu}, each as recorded")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
