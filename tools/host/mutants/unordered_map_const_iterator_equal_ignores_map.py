"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_const_iterator_equal_ignores_map",
    "file": "include/metl/static_unordered_map.hpp",
    "why": "const iterators of two maps with the same keys compare equal.",
    "kills": "ctest:static_unordered_map_test",
    "old": "friend bool operator==(const const_iterator& lhs, const const_iterator& rhs) noexcept {\n      return lhs.map_ == rhs.map_ && lhs.index_ == rhs.index_;",
    "new": "friend bool operator==(const const_iterator& lhs, const const_iterator& rhs) noexcept {\n      return lhs.index_ == rhs.index_;",
}
