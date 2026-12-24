#!/usr/bin/env python3
"""One hardening level per project, set in CMake, reaches every target or stops the build.

METL_HARDENING_LEVEL puts the level on metl::metl, so a library and an
application that both link it agree. This builds a small project of each kind,
a static library whose function returns a METL type (which the linker does not
check, #796) and an application that calls it:

  P1  the level reaches both, however METL is found: add_subdirectory() after a
      plain set(), after a cache entry, and find_package() of an installed
      package with or without a level of its own;
  P2  a target that asks for another level does not compile, whichever is higher
      and wherever it asks, and the message names the setting;
  P3  a level that is not 0, 1 or 2, or not the installed package's, stops the
      configuration;
  P4  with no level set, a target chooses its own, as before.

--self-test builds against a copy of METL whose header does not compare the two
levels, and fails unless P2 notices.
"""
import argparse
import concurrent.futures
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
MISMATCH = "METL_HARDENING differs from"

READER = """#include "reader.hpp"
metl::fixed_vector<int, 4> read() { metl::fixed_vector<int, 4> v; v.push_back(METL_HARDENING); return v; }
"""
HEADER = """#pragma once
#include <metl/fixed_vector.hpp>
metl::fixed_vector<int, 4> read();
"""
# Exits with 10 * library level + application level.
APP = """#include "reader.hpp"
int main() { return read()[0] * 10 + METL_HARDENING; }
"""
PROJECT = """cmake_minimum_required(VERSION 3.16)
project(consumer CXX)
set(CMAKE_CXX_STANDARD 17)
{before}
{metl}
add_library(reader STATIC reader.cpp)
target_link_libraries(reader PUBLIC metl::metl)
add_executable(app app.cpp)
target_link_libraries(app PRIVATE reader)
{after}
"""


def run(argv):
    done = subprocess.run([str(a) for a in argv], capture_output=True, text=True)
    return done.returncode, done.stdout + done.stderr


def install(source, prefix, work, level):
    build = work / f"metl-build-{prefix.name}"
    code, text = run(["cmake", "-S", source, "-B", build, "-DMETL_BUILD_TESTS=OFF",
                      f"-DCMAKE_INSTALL_PREFIX={prefix}", f"-DMETL_HARDENING_LEVEL={level}"])
    if code == 0:
        code, text = run(["cmake", "--install", build])
    if code != 0:
        sys.exit(f"could not install METL with level {level!r}:\n{text[-2000:]}")


def cases(source, work):
    """(name, before, metl, after, extra cmake arguments, what must happen)"""
    sub = f'add_subdirectory("{source.as_posix()}" metl)'
    package = "find_package(metl CONFIG REQUIRED)"
    plain, leveled = f"-DCMAKE_PREFIX_PATH={work / 'plain'}", f"-DCMAKE_PREFIX_PATH={work / 'leveled'}"

    def own(level):
        return f"target_compile_definitions(app PRIVATE METL_HARDENING={level})"

    return [
        ("P1 add_subdirectory, plain set()", "set(METL_HARDENING_LEVEL 2)", sub, "", [], 22),
        ("P1 add_subdirectory, cache entry", "", sub, "", ["-DMETL_HARDENING_LEVEL=0"], 0),
        ("P1 a target repeats the level", "set(METL_HARDENING_LEVEL 2)", sub,
         own("METL_HARDENING_DEBUG"), [], 22),
        ("P1 package without a level, project sets it", "set(METL_HARDENING_LEVEL 2)", package, "", [plain], 22),
        ("P1 package with a level", "", package, "", [leveled], 22),
        ("P1 package with a level, project repeats it", "set(METL_HARDENING_LEVEL 2)", package, "", [leveled], 22),
        ("P2 a target asks for more", "set(METL_HARDENING_LEVEL 1)", sub, own(2), [], MISMATCH),
        ("P2 a target asks for less", "set(METL_HARDENING_LEVEL 1)", sub, own(0), [], MISMATCH),
        ("P2 the compiler flags ask for less", "set(METL_HARDENING_LEVEL 1)", sub, "",
         ["-DCMAKE_CXX_FLAGS=-DMETL_HARDENING=0"], MISMATCH),
        ("P2 a target against the package", "", package, own(0), [leveled], MISMATCH),
        ("P3 not a level", "set(METL_HARDENING_LEVEL DEBUG)", sub, "", [], "METL_HARDENING_LEVEL is 'DEBUG'"),
        ("P3 not a level, package", "set(METL_HARDENING_LEVEL 3)", package, "", [plain],
         "METL_HARDENING_LEVEL is '3'"),
        ("P3 not the package's level", "set(METL_HARDENING_LEVEL 1)", package, "", [leveled],
         "this METL package has level 2"),
        ("P4 no level", "", sub, "", [], 11),
        ("P4 no level, a target sets its own", "", sub, own(0), [], 10),
    ]


def judge(case, number, work, cxx):
    name, before, metl, after, arguments, expected = case
    source = work / f"case{number}"
    source.mkdir()
    (source / "CMakeLists.txt").write_text(PROJECT.format(before=before, metl=metl, after=after))
    for file, text in (("reader.hpp", HEADER), ("reader.cpp", READER), ("app.cpp", APP)):
        (source / file).write_text(text)
    build = source / "build"
    code, text = run(["cmake", "-S", source, "-B", build, f"-DCMAKE_CXX_COMPILER={cxx}", *arguments])
    if code == 0:
        code, text = run(["cmake", "--build", build])
    if isinstance(expected, str):
        # CMake wraps its messages, so compare without the line breaks.
        found = expected in re.sub(r"\s+", " ", text)
        return name, code != 0 and found, f"expected to stop with {expected!r}, build returned {code}:\n{text[-1500:]}"
    if code != 0:
        return name, False, f"did not build:\n{text[-1500:]}"
    got = run([build / "app"])[0]
    return name, got == expected, f"library and application levels are {got:02d}, expected {expected:02d}"


def check(source, cxx, only=""):
    """The names of the cases that failed."""
    with tempfile.TemporaryDirectory() as directory:
        work = pathlib.Path(directory)
        install(source, work / "plain", work, "")
        install(source, work / "leveled", work, 2)
        chosen = [c for c in cases(source, work) if c[0].startswith(only)]
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            results = list(pool.map(lambda c: judge(c[1], c[0], work, cxx), enumerate(chosen)))
    failed = []
    for name, good, why in results:
        print(f"  {'ok  ' if good else 'FAIL'}  {name}{'' if good else ': ' + why}")
        if not good:
            failed.append(name)
    return failed


def self_test(cxx):
    with tempfile.TemporaryDirectory() as directory:
        copy = pathlib.Path(directory) / "metl"
        shutil.copytree(ROOT, copy, ignore=shutil.ignore_patterns(".git", "build*"))
        header = copy / "include/metl/detail/abi.hpp"
        text = header.read_text()
        broken = text.replace("#elif METL_HARDENING != METL_PROJECT_HARDENING", "#elif 0")
        if broken == text:
            print("SELF-TEST FAILED: the comparison is not in abi.hpp", file=sys.stderr)
            return 1
        header.write_text(broken)
        failed = check(copy, cxx, only="P2")
        expected = [c[0] for c in cases(copy, copy) if c[0].startswith("P2")]
    if failed != expected:
        print(f"SELF-TEST FAILED: without the comparison only {failed} failed", file=sys.stderr)
        return 1
    print("self-test OK: every P2 case fails when the header does not compare the levels")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cxx", default="c++")
    parser.add_argument("--self-test", action="store_true")
    arguments = parser.parse_args()
    if arguments.self_test:
        return self_test(arguments.cxx)
    failed = check(ROOT, arguments.cxx)
    if failed:
        print(f"{len(failed)} case(s) failed", file=sys.stderr)
        return 1
    print("project hardening level OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
