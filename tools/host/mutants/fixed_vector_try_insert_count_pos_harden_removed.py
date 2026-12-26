"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_vector_try_insert_count_pos_harden_removed",
    "file": "include/metl/fixed_vector.hpp",
    "why": "try_insert(pos, n, value) at a position past end() on a full "
           "vector returns false instead of reporting the bad position.",
    "kills": "ctest:harden_floor_memory",
    "old": """  METL_NODISCARD bool try_insert(const_iterator pos, size_type n, const T& value) {
    METL_HARDEN(pos >= begin() && pos <= end());""",
    "new": "  METL_NODISCARD bool try_insert(const_iterator pos, size_type n, const T& value) {",
}
