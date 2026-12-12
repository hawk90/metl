"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# detail::ring_iterator (#776)
MUTANT = {
    "name": "ring_iterator_greater_equal_false_on_equal",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "an iterator is not >= an equal one.",
    "kills": "ctest:ring_buffer_test|fixed_deque_test",
    "old": """  METL_NODISCARD friend bool operator>=(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return !(lhs < rhs);""",
    "new": """  METL_NODISCARD friend bool operator>=(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return !(lhs <= rhs);""",
}
