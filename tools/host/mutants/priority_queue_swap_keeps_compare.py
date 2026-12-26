"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "priority_queue_swap_keeps_compare",
    "file": "include/metl/fixed_priority_queue.hpp",
    "why": "swap exchanges the elements but not the comparators, so each queue "
           "pops a heap built by the other's order (#755).",
    "kills": "ctest:fixed_priority_queue_test",
    "old": """    swap(compare(), other.compare());
    elements().swap(other.elements());""",
    "new": """    elements().swap(other.elements());""",
}
