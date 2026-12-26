"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "ring_move_assign_needs_nothrow_assign",
    "file": "include/metl/detail/ring_core.hpp",
    "why": """move assignment reports noexcept(false) for an element whose move assignment can throw, though it never assigns one (#849).""",
    "kills": "ctest:conformance_std_questions",
    "old": """ring_core&&, 3> other) noexcept(""",
    "new": """ring_core&&, 3> other) noexcept(std::is_nothrow_move_assignable_v<T> && """,
}
