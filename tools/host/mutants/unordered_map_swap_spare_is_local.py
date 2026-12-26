"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_swap_spare_is_local",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """A failed swap ends the element it holds aside before both maps are empty, so its destructor sees half-swapped maps.""",
    "kills": "ctest:invariant_sweep",
    "old": """        const typename chains::live_set mine = table_.forget_all();
        const typename chains::live_set theirs = other.table_.forget_all();
        spare.destroy();
""",
    "new": """        spare.destroy();
        const typename chains::live_set mine = table_.forget_all();
        const typename chains::live_set theirs = other.table_.forget_all();
""",
}
