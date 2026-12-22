"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_set move (#802)
MUTANT = {
    "name": "unordered_set_move_throw_keeps_source",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "A move that throws part-way leaves moved-from elements in the source, which "
           "are no longer where their value belongs.",
    "kills": "ctest:throwing_element",
    "old": """    const detail::clear_on_exit<static_unordered_set> emptied(other);
    if constexpr (Capacity != 0) {
      for (size_type i = other.occupied_.find_next_set(0); i < bucket_count;
           i = other.occupied_.find_next_set(i + 1)) {
        emplace(static_cast<Key&&>(*other.slot_value(i)));
      }
    }
""",
    "new": """    if constexpr (Capacity != 0) {
      for (size_type i = other.occupied_.find_next_set(0); i < bucket_count;
           i = other.occupied_.find_next_set(i + 1)) {
        emplace(static_cast<Key&&>(*other.slot_value(i)));
      }
    }
    other.clear();
""",
}
