"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_vector_emplace_ignores_constructor_reentry",
    "file": "include/metl/fixed_vector.hpp",
    "why": "an element constructor that inserts into the vector leaves a stale size, and the shift runs past the storage (#839).",
    "kills": "ctest:constructor_reentry",
    "old": """    METL_HARDEN(size_ == size_before);
""",
    "new": """    static_cast<void>(size_before);
""",
}
