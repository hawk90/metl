#!/usr/bin/env python3
"""Fail when a public header is outside the I1/I2 symbol audit (docs/SCOPE.md section 8)
or in none of the products in tests/scenarios/.

The audit proves only what its probe images link. Every public header must be
either used by one of PROBES or a SUPPORT header (tools/common/header_facts.py). A header used
means both an #include and a name from it: an #include alone instantiates nothing.

The scenarios are held to the same rule, with NOT_IN_A_SCENARIO as further excuses.

A SUPPORT header that a probe now uses, or that is gone, is an error.

Comments are removed first (#614): an #include or a name a comment still holds
links nothing.

Usage:
    tools/source/check_probe_coverage.py
    tools/source/check_probe_coverage.py --self-test
"""

import argparse
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "common"))
from common import coverage_problems, names_header, public_headers, strip_comments
from header_facts import SUPPORT

REPO = pathlib.Path(__file__).resolve().parents[2]

PROBES = ("tests/embedded/invariant_probe.cpp", "tests/embedded/invariant_api_probe.cpp")

# A name that proves the header is used, where it is not the header's own stem.
NAME_IN_HEADER = {
    "bit.hpp": "popcount",
    "endian.hpp": "byteswap",
    "format.hpp": "format_uint",
    "hash.hpp": "fnv1a",
    "lock.hpp": "guarded",
    "mmio.hpp": "mmio_ptr",
    "parse.hpp": "try_parse_uint",
    "register_access.hpp": "write_once",
    "scope_exit.hpp": "make_scope_exit",
    "wait.hpp": "cpu_relax",
}

# The same for the scenarios, where they use another name of the header.
NAME_IN_SCENARIO = {
    "bitfield.hpp": "bitfield_u32",
    "endian.hpp": "to_big_endian",
    "format.hpp": "format_hex",
    "hash.hpp": "hash_combine_all",
    "lock.hpp": "scoped_lock",
    "lookup_table.hpp": "make_lookup_table",
    "parse.hpp": "try_parse_hex",
    "wait.hpp": "wait_for_event",
}

NOT_IN_A_SCENARIO = {
    "mpmc_queue.hpp": "for several cores; the scenarios have one (#890)",
}

def used(header: str, probe_text: str, names: dict[str, str]) -> bool:
    return names_header(header, strip_comments(probe_text), names)


def check(headers: list[str], probe_text: str, names: dict[str, str], not_linked: dict[str, str],
          problem: str = "no probe includes and uses it. Add it to a probe") -> list[str]:
    linked = {header for header in headers if used(header, probe_text, names)}
    errors = coverage_problems(headers, linked, not_linked, problem)
    return errors + [f"{header}: named in NAME_IN_HEADER, but there is no such public header"
                     for header in sorted(set(names) - set(headers))]


def self_test() -> int:
    headers = ["good.hpp", "coro/task.hpp", "unused.hpp", "listed.hpp"]
    probe = "#include <metl/good.hpp>\n#include <metl/coro/task.hpp>\n#include <metl/unused.hpp>\nmetl::good g; metl::coro::task t;\n"
    errors = check(headers, probe, {}, {"listed.hpp": "reason"})
    failures = []
    if len(errors) != 1 or not errors[0].startswith("unused.hpp"):
        failures.append(f"an included but unused header must be the one error, got {errors}")
    errors = check(["a.hpp"], "metl::a x;", {}, {})
    if len(errors) != 1:
        failures.append(f"a name without its #include must fail, got {errors}")
    errors = check(["good.hpp"], "#include <metl/good.hpp>\nmetl::good g;\n", {}, {"good.hpp": "reason"})
    if len(errors) != 1 or "remove it" not in errors[0]:
        failures.append(f"a stale excuse must fail, got {errors}")
    errors = check(["good.hpp"], "#include <metl/good.hpp>\nmetl::good g;\n", {}, {"gone.hpp": "reason"})
    if len(errors) != 1 or "no such" not in errors[0]:
        failures.append(f"an entry for a missing header must fail, got {errors}")
    errors = check(["bit.hpp"], "#include <metl/bit.hpp>\nmetl::popcount(1);\n", {"bit.hpp": "popcount"}, {})
    if errors:
        failures.append(f"a NAME_IN_HEADER name must count, got {errors}")
    # #614: what a comment holds is not code.
    for name, probe in (
        ("a line comment", "// #include <metl/good.hpp>\n// metl::good g;\n"),
        ("a block comment", "/* #include <metl/good.hpp>\nmetl::good g; */\n"),
        ("a name in a comment", "#include <metl/good.hpp>\n// metl::good g;\n"),
        ("a line comment continued by a backslash", "#include <metl/good.hpp>\n// see \\\nmetl::good g;\n"),
    ):
        if used("good.hpp", probe, {}):
            failures.append(f"{name} must not count as use")
    if not used("good.hpp", 'const char* s = "/*";\n#include <metl/good.hpp>\nmetl::good g; // */\n', {}):
        failures.append("a \"/*\" inside a string literal must not start a comment")
    for failure in failures:
        print(f"self-test: {failure}", file=sys.stderr)
    if failures:
        return 1
    print("check_probe_coverage self-test OK")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--self-test", action="store_true")
    if parser.parse_args().self_test:
        return self_test()

    headers = public_headers(REPO)
    if not headers:
        print("error: no public headers found", file=sys.stderr)
        return 2
    probe_text = "".join((REPO / probe).read_text() for probe in PROBES)
    errors = check(headers, probe_text, NAME_IN_HEADER, SUPPORT)
    scenarios = "".join(path.read_text() for path in sorted((REPO / "tests" / "scenarios").iterdir()))
    errors += check(headers, scenarios, NAME_IN_HEADER | NAME_IN_SCENARIO, SUPPORT | NOT_IN_A_SCENARIO,
                    "no scenario includes and uses it. Add it to one in tests/scenarios/")
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    if errors:
        return 1
    print(f"Probe coverage OK: {len(headers) - len(SUPPORT)} of {len(headers)} headers linked, {len(SUPPORT)} listed with a reason; "
          f"{len(headers) - len(SUPPORT) - len(NOT_IN_A_SCENARIO)} in a scenario")
    return 0


if __name__ == "__main__":
    sys.exit(main())
