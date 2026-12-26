"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_iterator_equal_ignores_set",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "iterators of two sets with the same keys compare equal.",
    "kills": "ctest:static_unordered_set_test",
    "old": "return lhs.set_ == rhs.set_ && lhs.index_ == rhs.index_;",
    "new": "return lhs.index_ == rhs.index_;",
}
