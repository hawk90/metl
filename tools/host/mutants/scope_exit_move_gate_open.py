"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "scope_exit_move_gate_open",
    "file": "include/metl/scope_exit.hpp",
    "why": "a guard over a move-only callable whose move can throw keeps a move constructor, with nothing safe to build it from (#744).",
    "kills": "ctest:scope_exit",
    "old": """  static constexpr bool movable = std::is_nothrow_move_constructible_v<F> || std::is_copy_constructible_v<F>;""",
    "new": """  static constexpr bool movable = true;""",
}
