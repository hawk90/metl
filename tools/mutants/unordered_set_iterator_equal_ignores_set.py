"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# static_unordered_set::const_iterator (#780)
MUTANT = {
    "name": "unordered_set_iterator_equal_ignores_set",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "iterators of two sets with the same keys compare equal.",
    "kills": "ctest:static_unordered_set_test",
    "old": "return lhs.set_ == rhs.set_ && lhs.index_ == rhs.index_;",
    "new": "return lhs.index_ == rhs.index_;",
}
