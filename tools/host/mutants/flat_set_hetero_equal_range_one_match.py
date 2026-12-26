"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_hetero_equal_range_one_match",
    "file": "include/metl/flat_set.hpp",
    "why": "a heterogeneous equal_range stops after the first match, though a "
           "transparent key can match several elements (#755).",
    "kills": "ctest:flat_set_test",
    "old": """  METL_NODISCARD std::pair<iterator, iterator> equal_range(const K& key) noexcept(compare_cannot_throw<K>) {
    const size_type lo = lower_bound_index(key);
    const size_type hi = upper_bound_index_from(key, lo);""",
    "new": """  METL_NODISCARD std::pair<iterator, iterator> equal_range(const K& key) noexcept(compare_cannot_throw<K>) {
    const size_type lo = lower_bound_index(key);
    const size_type hi = upper_bound_index_from(key, lo) > lo ? lo + 1 : lo;""",
}
