"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_map_erase_iterator_past_end",
    "file": "include/metl/flat_map.hpp",
    "why": "flat_map::erase(iterator) returns the erased position unclamped, past end() "
           "when the erased element's destructor erased the rest (#770).",
    "kills": "ctest:removal_reentrancy_test",
    "old": """    return iterator(data() + (index < table_.comp_size.value ? index : table_.comp_size.value));""",
    "new": """    return iterator(data() + index);""",
}
