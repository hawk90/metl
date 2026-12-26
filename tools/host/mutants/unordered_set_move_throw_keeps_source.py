"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_move_throw_keeps_source",
    "file": "include/metl/static_unordered_set.hpp",
    "why": """A move that throws part-way leaves moved-from elements in the source, which are no longer where their value belongs.""",
    "kills": "ctest:throwing_element",
    "old": """        other.table_.destroy_slots(other.table_.forget_all());
        throw;""",
    "new": """        throw;""",
}
