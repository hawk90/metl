"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_erase_skips_next",
    "file": "include/metl/static_unordered_set.hpp",
    "why": """erase(iterator) resumes the scan two slots on, so when the next element sits in the adjacent slot it is skipped instead of returned.""",
    "kills": "ctest:conformance_std_parity",
    "old": """    return iterator(this, pos.index_ + 1);""",
    "new": """    return iterator(this, pos.index_ + 2);""",
}
