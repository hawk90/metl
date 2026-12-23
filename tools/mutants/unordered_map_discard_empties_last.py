"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_discard_empties_last",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """A failed swap destroys its elements before the map reports itself empty, so a destructor that erases its own element destroys it a second time (#803).""",
    "kills": "ctest:invariant_sweep",
    "old": """        const typename chains::live_set mine = forget_all();
        const typename chains::live_set theirs = other.forget_all();
        spare.destroy();
        destroy_slots(mine);
        other.destroy_slots(theirs);
""",
    "new": """        spare.destroy();
        destroy_slots(index().live());
        other.destroy_slots(other.index().live());
        (void)forget_all();
        (void)other.forget_all();
""",
}
