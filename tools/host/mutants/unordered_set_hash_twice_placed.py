"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_hash_twice_placed",
    "file": "include/metl/static_unordered_set.hpp",
    "why": """an insert links the new element under another hash than a lookup uses, so it is not found.""",
    "kills": "ctest:static_unordered_set_test",
    "old": """    table_.index().attach(slot, hash);""",
    "new": """    table_.index().attach(slot, hash + 1);""",
}
