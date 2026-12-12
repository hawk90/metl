"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_transparent_erase_reads_past_end",
    "file": "include/metl/flat_set.hpp",
    "why": "flat_set's transparent erase of a key above every key compares the slot "
           "past size(), and a stale element there equal to the key is erased (#770).",
    "kills": "ctest:flat_set_test",
    "old": """  bool erase(const K& key) noexcept(compare_cannot_throw<K> && relocate_cannot_throw) {
    const size_type index = lower_bound_index(key);
    if (index >= comp_size_.value || comp_size_.functor()(key, data()[index])) {
      return false;
    }""",
    "new": """  bool erase(const K& key) noexcept(compare_cannot_throw<K> && relocate_cannot_throw) {
    const size_type index = lower_bound_index(key);
    if (comp_size_.functor()(key, data()[index])) {
      return false;
    }""",
}
