"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_priority_queue_compares_mutable_elements",
    "file": "include/metl/fixed_priority_queue.hpp",
    "why": "the heap passes non-const elements, so a comparator overload that "
           "throws only on those terminates a noexcept pop (#794).",
    "kills": "ctest:throwing_element_test",
    "old": """    return static_cast<bool>(compare()(a, b));""",
    "new": """    return static_cast<bool>(compare()(const_cast<T&>(a), const_cast<T&>(b)));""",
}
