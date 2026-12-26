"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "chained_index_freed_slot_lost",
    "file": "include/metl/detail/chained_index.hpp",
    "why": """an erase does not hand its slot back, so a container that erases and inserts runs out of slots.""",
    "kills": "ctest:unordered_churn",
    "old": """    freed_ = gone;
""",
    "new": """""",
}
