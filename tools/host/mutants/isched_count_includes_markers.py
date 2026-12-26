"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "isched_count_includes_markers",
    "file": "tests/control/intrusive_scheduler.hpp",
    "why": "size() counts the running rounds' markers as tasks.",
    "kills": "ctest:metl_intrusive_scheduler_test",
    "old": "return tasks_.size() - (2 * rounds_);",
    "new": "return tasks_.size();",
}
