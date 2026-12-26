"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "lookup_table_last_entry_wins",
    "file": "include/metl/lookup_table.hpp",
    "why": 'of two entries with one key, a lookup finds the last instead of the first (#757).',
    "kills": "ctest:lookup_table",
    "old": """      for (size_type i = 0; i < Size; ++i) {
        if (entries_[i].key == key)""",
    "new": """      for (size_type i = Size; i-- > 0;) {
        if (entries_[i].key == key)""",
}
