"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "priority_queue_move_assign_needs_nothrow_assign",
    "file": "include/metl/fixed_priority_queue.hpp",
    "why": """move assignment reports noexcept(false) for an element whose move assignment can throw, though it never assigns one (#849).""",
    "kills": "ctest:conformance_std_questions",
    "old": """operator=(heap_array&& other) noexcept(""",
    "new": """operator=(heap_array&& other) noexcept(std::is_nothrow_move_assignable_v<T> && """,
}
