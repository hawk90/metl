#!/usr/bin/env python3
"""Compile the barriers of register_access.hpp and compare the fences they emit.

`dmb ish` in place of `dmb sy`, or `fence rw,rw` in place of `fence iorw,iorw`,
orders memory shared between threads but not a DMA master or a peripheral. Every
test still passes with it: only the instruction shows the difference (#586, #271).

Usage:
    tools/target/check_barriers.py                       # the targets whose compiler is here
    tools/target/check_barriers.py --require-all         # a missing compiler is a failure (CI)
    tools/target/check_barriers.py --arm-gxx <path>      # the arm-none-eabi-g++ to use
    tools/target/check_barriers.py --self-test           # prove the check bites
"""

import argparse
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
BARRIERS = ("full", "acquire", "release")
PROBE = "#include <metl/register_access.hpp>\n" + "".join(
    f'extern "C" void probe_{name}() {{ metl::barrier_{name}(); }}\n' for name in BARRIERS)

ARM32 = ("dmb sy", "dmb sy", "dmb sy")
AARCH64 = ("dmb sy", "dmb ld", "dmb sy")
RISCV = ("fence iorw,iorw", "fence ir,iorw", "fence iorw,ow")
ARM_GXX = "arm-none-eabi-g++"
# (target, compiler, flags, the fence of each of BARRIERS)
TARGETS = [
    ("cortex-m0", ARM_GXX, ["-mcpu=cortex-m0", "-mthumb"], ARM32),
    ("cortex-m3", ARM_GXX, ["-mcpu=cortex-m3", "-mthumb"], ARM32),
    ("cortex-m7", ARM_GXX, ["-mcpu=cortex-m7", "-mthumb"], ARM32),
    ("cortex-a7", ARM_GXX, ["-mcpu=cortex-a7", "-marm"], ARM32),
    ("aarch64", "aarch64-linux-gnu-g++", [], AARCH64),
    ("riscv64", "riscv64-linux-gnu-g++", [], RISCV),
]


def fences(assembly):
    """{barrier: [its fence instructions]} from the compiler's -S output."""
    found = {}
    current = None
    for line in assembly.splitlines():
        label = re.match(r"_?probe_(\w+):", line)
        if label:
            current = found.setdefault(label.group(1), [])
            continue
        instruction = re.match(r"\s+((?:dmb|dsb|isb|fence|mfence|mcr)\b[^;@#/]*)", line)
        if instruction and current is not None:
            current.append(re.sub(r",\s+", ",", " ".join(instruction.group(1).split())))
    return found


def compare(target, assembly, expected):
    """The barriers of `target` whose fence is not the expected one."""
    found = fences(assembly)
    return [f"{target}: barrier_{name}() emits {found.get(name)}, expected ['{want}']"
            for name, want in zip(BARRIERS, expected) if found.get(name) != [want]]


def check(target, compiler, flags, expected, include=REPO / "include"):
    with tempfile.TemporaryDirectory() as tmp:
        probe = Path(tmp) / "probe.cpp"
        probe.write_text(PROBE, encoding="utf-8")
        command = [compiler, "-std=c++17", "-O2", "-fno-exceptions", "-fno-rtti", *flags, f"-I{include}", str(probe)]
        listing = subprocess.run([*command, "-S", "-o", "-"], capture_output=True, text=True)
        # GCC copies an asm statement into the listing unread; the assembler reads it.
        assembled = subprocess.run([*command, "-c", "-o", str(Path(tmp) / "probe.o")], capture_output=True, text=True)
    for result in (listing, assembled):
        if result.returncode != 0:
            return [f"{target}: the probe does not build\n{result.stderr.strip()[:1500]}"]
    return compare(target, listing.stdout, expected)


def targets(arm_gxx=None):
    """TARGETS with each compiler resolved; None where it is not installed."""
    found = [(name, arm_gxx if arm_gxx and compiler == ARM_GXX else shutil.which(compiler), flags, expected)
             for name, compiler, flags, expected in TARGETS]
    if platform.machine() in ("arm64", "aarch64"):  # the host compiler is an AArch64 one
        found = [(name, compiler or (shutil.which("c++") if name == "aarch64" else None), flags, expected)
                 for name, compiler, flags, expected in found]
    return found


def self_test():
    failures = []
    good = "\n".join(f"_probe_{name}: ; @x\n\t.cfi_startproc\n\t{fence.replace(' ', chr(9)).replace(',', ', ')}  ; c\n\tret"
                     for name, fence in zip(BARRIERS, AARCH64))
    if compare("good", good, AARCH64):
        failures.append(f"the right fences were rejected: {compare('good', good, AARCH64)}")
    for label, text in (("a weaker domain", good.replace("dmb\tsy", "dmb\tish")),
                        ("a missing fence", good.replace("dmb\tld", "nop")),
                        ("a second fence", good.replace("dmb\tld", "dmb\tld\n\tdmb\tsy")),
                        ("an empty listing", "")):
        if not compare("bad", text, AARCH64):
            failures.append(f"{label} was accepted")
    for failure in failures:
        print(f"SELF-TEST FAILED: {failure}", file=sys.stderr)
    if not failures:
        print("self-test passed: a weaker, missing or extra fence and an empty listing are rejected")
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--require-all", action="store_true", help="fail when a target's compiler is missing")
    parser.add_argument("--arm-gxx", help=f"the {ARM_GXX} to use, instead of the one on PATH")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return self_test()

    problems = []
    checked = []
    for name, compiler, flags, expected in targets(args.arm_gxx):
        if compiler is None:
            print(f"{name}: no compiler here, not checked")
            if args.require_all:
                problems.append(f"{name}: no compiler")
            continue
        problems += check(name, compiler, flags, expected)
        checked.append(name)
    for problem in problems:
        print(f"::error::{problem}", file=sys.stderr)
    if not problems:
        print(f"register_access.hpp emits the device-ordering fences on: {', '.join(checked) or 'nothing checked'}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
