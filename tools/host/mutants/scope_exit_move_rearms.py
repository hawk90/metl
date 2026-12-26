"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "scope_exit_move_rearms",
    "file": "include/metl/scope_exit.hpp",
    "why": "moving a released guard arms the new one, so a cleanup the caller cancelled runs (#744).",
    "kills": "ctest:scope_exit",
    "old": """      : func_(static_cast<move_source>(other.func_)), active_(other.active_) {""",
    "new": """      : func_(static_cast<move_source>(other.func_)), active_(true) {""",
}
