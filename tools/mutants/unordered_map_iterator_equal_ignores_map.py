"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# static_unordered_map::iterator (#780)
MUTANT = {
    "name": "unordered_map_iterator_equal_ignores_map",
    "file": "include/metl/static_unordered_map.hpp",
    "why": "iterators of two maps with the same keys compare equal.",
    "kills": "ctest:static_unordered_map_test",
    "old": "friend bool operator==(const iterator& lhs, const iterator& rhs) noexcept {\n      return lhs.map_ == rhs.map_ && lhs.index_ == rhs.index_;",
    "new": "friend bool operator==(const iterator& lhs, const iterator& rhs) noexcept {\n      return lhs.index_ == rhs.index_;",
}
