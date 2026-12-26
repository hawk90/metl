#!/usr/bin/env python3
"""Every type with an `erase_if` runs the shared erase_if properties (#895).

An erase_if that asked its predicate twice passed the whole suite in all six
containers (#874). tests/conformance/conformance_erase_if_test.cpp now checks
how each of them behaves, but only a type whose adapter in conformance.hpp has
an `erase_if`. This fails when a header has one and its adapter does not, so a
seventh container cannot arrive without those checks.

Whether a header has an `erase_if` is read from its code, detail/ and exp/
included. That every registered adapter is in the registry is
check_conformance.py's rule.

Usage:
    tools/source/check_erase_if_registered.py
    tools/source/check_erase_if_registered.py --self-test   # prove the check bites
"""

import argparse
import pathlib
import re
import sys

from check_conformance import INCLUDE, REGISTRY, TAG  # also puts tools/common on the path
from common import coverage_problems, strip_comments

# {header: why the shared properties cannot run on its erase_if}
EXCUSED: dict[str, str] = {}

# A declaration or definition, not a call through an object or a namespace.
DECLARES = re.compile(r"(?<![\w.>:])erase_if\s*\(")


def headers_with_erase_if(texts: dict[str, str]) -> set[str]:
    return {header for header, text in texts.items() if DECLARES.search(strip_comments(text))}


def adapters_with_erase_if(registry_text: str) -> set[str]:
    """The headers whose adapter declares an `erase_if`."""
    found = set()
    for tag in TAG.finditer(registry_text):
        body = registry_text[tag.end():registry_text.index("\n};", tag.end())]
        if DECLARES.search(strip_comments(body)):
            found.add(tag.group(1))
    return found


def check(texts: dict[str, str], registry_text: str, excused: dict[str, str]) -> list[str]:
    return coverage_problems(headers_with_erase_if(texts), adapters_with_erase_if(registry_text), excused,
                             f"has an erase_if its adapter in {REGISTRY.name} does not pass on. Add "
                             "`erase_if` to the adapter, or say in EXCUSED why it cannot be checked")


def self_test() -> int:
    has = "template <typename T>\nstd::size_t erase_if(a<T>& c, P pred) {\n"
    calls = "// erase_if(c, pred) is not offered\nvoid f() { other.erase_if(p); metl::erase_if(o, p); }\n"
    adapter = "// conformance-header: a.hpp\nstruct a_adapter {\n%s\n};\nstruct next { int erase_if(int); };\n"
    passes_on = adapter % "  static std::size_t erase_if(C& c, Pred pred) {\n  }"
    without = adapter % "  // erase_if(c, pred)\n  static void clear(C& c) {\n  }"
    cases = (
        ("passed on", {"a.hpp": has}, passes_on, {}, 0),
        ("not passed on", {"a.hpp": has}, without, {}, 1),
        ("a header without an adapter", {"b.hpp": has}, passes_on, {}, 1),
        ("in detail/", {"detail/b.hpp": has}, passes_on, {}, 1),
        ("only called or mentioned", {"b.hpp": calls}, passes_on, {}, 0),
        ("excused", {"a.hpp": has}, without, {"a.hpp": "why"}, 0),
        ("excused but passed on", {"a.hpp": has}, passes_on, {"a.hpp": "why"}, 1),
        ("excused without an erase_if", {"b.hpp": calls}, without, {"b.hpp": "why"}, 1),
    )
    failures = [f"{name}: {len(got)} problem(s), want {want}: {got}"
                for name, texts, registry, excused, want in cases
                if len(got := check(texts, registry, excused)) != want]
    for failure in failures:
        print(f"SELF-TEST FAILED: {failure}", file=sys.stderr)
    if failures:
        return 1
    print("self-test passed: an erase_if without its adapter's, and an excuse nothing needs, are rejected")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--self-test", action="store_true")
    if parser.parse_args().self_test:
        return self_test()
    texts = {path.relative_to(INCLUDE).as_posix(): path.read_text(encoding="utf-8")
             for path in pathlib.Path(INCLUDE).rglob("*.hpp")}
    found = headers_with_erase_if(texts)
    if not found:
        print("::error::no header with an erase_if was found: the search is broken", file=sys.stderr)
        return 1
    problems = check(texts, REGISTRY.read_text(encoding="utf-8"), EXCUSED)
    for problem in problems:
        print(f"::error::{problem}", file=sys.stderr)
    if problems:
        return 1
    print(f"erase_if: all {len(found)} types that have one run the shared properties")
    return 0


if __name__ == "__main__":
    sys.exit(main())
