"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_transparent_erase_takes_all",
    "file": "include/metl/static_unordered_set.hpp",
    "why": """erase of a key of another type takes every match, not one (#785).""",
    "kills": "ctest:associative_erase_key_test",
    "old": """  bool erase(const K& key) noexcept(lookup_cannot_throw<K>) {
    link* const at = table_.find_link(key);
    if (at == nullptr) {
      return false;
    }

    table_.destroy_at(at);
    return true;
  }

""",
    "new": """  bool erase(const K& key) noexcept(lookup_cannot_throw<K>) {
    link* const at = table_.find_link(key);
    if (at == nullptr) {
      return false;
    }

    for (link* next = at; next != nullptr; next = table_.find_link(key)) {
      table_.destroy_at(next);
    }
    return true;
  }

""",
}
