"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_erase_if_skips_after_nested_erase",
    "file": "include/metl/flat_set.hpp",
    "why": "erase_if goes on from the returned iterator although a destructor erased an earlier element, and leaves one that matches (#832).",
    "kills": "ctest:removal_reentrancy",
    "old": """        if (set.size() + 1 < size_before) {""",
    "new": """        if (set.size() > size_before) {""",
}
