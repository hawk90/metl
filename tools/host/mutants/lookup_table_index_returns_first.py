"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "lookup_table_index_returns_first",
    "file": "include/metl/lookup_table.hpp",
    "why": "nth() returns entry 0 whatever the index.",
    "kills": "ctest:lookup_table_test",
    "old": """    METL_ASSERT(index < Size);
    if constexpr (Size > 0) {
      return entries_[index];""",
    "new": """    METL_ASSERT(index < Size);
    if constexpr (Size > 0) {
      return entries_[0];""",
}
