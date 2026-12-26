"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_map_destructor_not_trivial",
    "file": "include/metl/flat_map.hpp",
    "why": "a flat_map of trivial elements has a non-trivial destructor again, so each global "
           "one registers it through __cxa_atexit (#271).",
    "kills": "tool:clang++ -std=c++17 -fsyntax-only -Iinclude -Itests tests/containers/container_destructor_test.cpp",
    "old": "~flat_map() = default;",
    "new": "~flat_map() {}",
}
