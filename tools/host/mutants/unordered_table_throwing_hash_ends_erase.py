"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_table_throwing_hash_ends_erase",
    "file": "include/metl/detail/chained_table.hpp",
    "why": """erase(iterator) hashes the key without a handler, so a hasher that throws terminates the program.""",
    "kills": "ctest:throwing_element",
    "old": """    if constexpr (!hash_cannot_throw) {
      try {
        return index().link_to(""",
    "new": """    if constexpr (false) {
      try {
        return index().link_to(""",
}
