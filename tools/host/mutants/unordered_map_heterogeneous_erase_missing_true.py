"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_heterogeneous_erase_missing_true",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """heterogeneous erase of an absent key reports that it erased something.""",
    "kills": "ctest:static_unordered_map_test",
    "old": """  bool erase(const K& key) noexcept(lookup_cannot_throw<K>) {
    link* const at = table_.find_link(key);
    if (at == nullptr) {
      return false;""",
    "new": """  bool erase(const K& key) noexcept(lookup_cannot_throw<K>) {
    link* const at = table_.find_link(key);
    if (at == nullptr) {
      return true;""",
}
