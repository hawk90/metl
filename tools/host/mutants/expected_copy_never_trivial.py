"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_copy_never_trivial",
    "file": "include/metl/expected.hpp",
    "why": "expected's copy constructor is user-provided for every T and E, so "
           "expected<int, int> is not trivially copyable (#163).",
    "kills": "tool:clang++ -std=c++17 -fsyntax-only -Iinclude -Itests tests/vocab/expected_triviality_test.cpp",
    "old": "std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_constructible_v<E>,",
    "new": "false,",
}
