"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "optional_swap_needs_nothrow_assign",
    "file": "include/metl/optional.hpp",
    "why": """swap reports noexcept(false) for an element whose move assignment can throw, though it never assigns one (#849).""",
    "kills": "ctest:conformance_std_questions",
    "old": """void swap(optional& other) noexcept(""",
    "new": """void swap(optional& other) noexcept(std::is_nothrow_move_assignable_v<T> && """,
}
