"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_erase_iterator_past_end",
    "file": "include/metl/flat_set.hpp",
    "why": "flat_set::erase(iterator) returns the erased position unclamped, past end() "
           "when the erased element's destructor erased the rest (#770).",
    "kills": "ctest:removal_reentrancy_test",
    "old": """    return iterator(data() + (index < comp_size_.value ? index : comp_size_.value));""",
    "new": """    return iterator(data() + index);""",
}
