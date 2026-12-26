"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "event_dispatcher_clear_restarts_ids",
    "file": "include/metl/event_dispatcher.hpp",
    "why": 'clear() issues ids from the start again, so an id from before names a new listener (#757).',
    "kills": "ctest:event_dispatcher_reentrancy",
    "old": """  void clear() noexcept {
    for""",
    "new": """  void clear() noexcept {
    next_id_ = 1;
    for""",
}
