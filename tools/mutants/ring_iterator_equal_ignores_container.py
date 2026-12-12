"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# detail::ring_iterator (#780)
MUTANT = {
    "name": "ring_iterator_equal_ignores_container",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "iterators of two rings with the same contents compare equal.",
    "kills": "ctest:ring_buffer_test|fixed_deque_test",
    "old": "return lhs.index_ == rhs.index_ && lhs.container_ == rhs.container_;",
    "new": "return lhs.index_ == rhs.index_;",
}
