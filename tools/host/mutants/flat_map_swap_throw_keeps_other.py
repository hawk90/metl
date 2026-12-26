"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_map_swap_throw_keeps_other",
    "file": "include/metl/flat_map.hpp",
    "why": "When an element move throws part-way through swap, only this map is "
           "cleared, and the other keeps an array that is no longer sorted.",
    "kills": "ctest:throwing_element",
    "old": """        discard();
        other.discard();
        throw;""",
    "new": """        discard();
        throw;""",
}
