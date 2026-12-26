"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fsm_self_transition_skips_exit",
    "file": "include/metl/fsm.hpp",
    "why": 'a transition to the same state enters it again without having left it (#757).',
    "kills": "ctest:fsm_reentrancy",
    "old": """    if (entered_) {
""",
    "new": """    if (entered_ && !(previous == next)) {
""",
}
