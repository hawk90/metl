"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_discard_empties_last",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """A failed swap destroys its elements before the map reports itself empty, so a destructor that erases its own element destroys it a second time (#803).""",
    "kills": "ctest:invariant_sweep",
    "old": """        const typename chains::live_set mine = table_.forget_all();
        const typename chains::live_set theirs = other.table_.forget_all();
        spare.destroy();
        table_.destroy_slots(mine);
        other.table_.destroy_slots(theirs);
""",
    "new": """        spare.destroy();
        table_.destroy_slots(table_.index().live());
        other.table_.destroy_slots(other.table_.index().live());
        (void)table_.forget_all();
        (void)other.table_.forget_all();
""",
}
