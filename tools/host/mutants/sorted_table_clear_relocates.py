"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "sorted_table_clear_relocates",
    "file": "include/metl/detail/sorted_table.hpp",
    "why": "clear() of flat_map and flat_set moves each element into a temporary before "
           "destroying it: N needless moves, and std::terminate when the move throws.",
    "kills": "ctest:throwing_element",
    "old": """      storage().data()[comp_size.value].~Value();""",
    "new": """      Value leaving(static_cast<Value&&>(storage().data()[comp_size.value]));
      storage().data()[comp_size.value].~Value();""",
}
