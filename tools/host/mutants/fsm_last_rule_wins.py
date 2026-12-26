"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fsm_last_rule_wins",
    "file": "include/metl/fsm.hpp",
    "why": 'of two rules for one state and event, dispatch uses the last instead of the first (#757).',
    "kills": "ctest:fsm_reentrancy",
    "old": """      for (std::size_t i = 0; i < TransitionCount; ++i) {
        if""",
    "new": """      for (std::size_t i = TransitionCount; i-- > 0;) {
        if""",
}
