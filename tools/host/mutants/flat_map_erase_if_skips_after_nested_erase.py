"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_map_erase_if_skips_after_nested_erase",
    "file": "include/metl/flat_map.hpp",
    "why": "erase_if goes on from the returned iterator although a destructor erased an earlier element, and leaves one that matches (#832).",
    "kills": "ctest:removal_reentrancy",
    "old": """        if (map.size() + 1 < size_before) {""",
    "new": """        if (map.size() > size_before) {""",
}
