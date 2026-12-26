"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fsm_entry_after_nested_entry",
    "file": "include/metl/fsm.hpp",
    "why": "a transition whose action dispatches into the same target state runs that "
           "state's entry hook twice: once in the nested dispatch, once after it (#770).",
    "kills": "ctest:fsm_reentrancy",
    "old": """    if (!entered_ && current_state_ == next) {""",
    "new": """    if (current_state_ == next) {""",
}
