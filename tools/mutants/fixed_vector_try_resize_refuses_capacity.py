"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::fixed_vector (#776)
MUTANT = {
    "name": "fixed_vector_try_resize_refuses_capacity",
    "file": "include/metl/fixed_vector.hpp",
    "why": "try_resize(Capacity) is refused although Capacity elements fit.",
    "kills": "ctest:fixed_vector_test",
    "old": """  METL_NODISCARD bool try_resize(size_type n) {
    if (n > Capacity) {""",
    "new": """  METL_NODISCARD bool try_resize(size_type n) {
    if (n >= Capacity) {""",
}
