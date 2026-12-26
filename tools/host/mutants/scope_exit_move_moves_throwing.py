"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "scope_exit_move_moves_throwing",
    "file": "include/metl/scope_exit.hpp",
    "why": "the move constructor moves a callable whose move can throw, so a throw leaves the source armed with a moved-from callable (#744).",
    "kills": "ctest:scope_exit",
    "old": """  using move_source = std::conditional_t<std::is_nothrow_move_constructible_v<F>, F&&, const F&>;""",
    "new": """  using move_source = F&&;""",
}
