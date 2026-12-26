"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "gated_parameter_takes_empty_braces",
    "file": "include/metl/detail/copy_move_gate.hpp",
    "why": """`container = {}` is ambiguous for an element that cannot be copied (#836).""",
    "kills": "tool:clang++ -std=c++17 -fsyntax-only -Iinclude -Itests tests/containers/copy_move_traits_test.cpp",
    "old": """  explicit unusable_copy_move_parameter(std::integral_constant<int, Which>) = delete;""",
    "new": """  unusable_copy_move_parameter() = delete;
  unusable_copy_move_parameter(const unusable_copy_move_parameter&) = delete;""",
}
