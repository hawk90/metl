"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::flat_map recovery (#803)
MUTANT = {
    "name": "flat_map_discard_empties_last",
    "file": "include/metl/flat_map.hpp",
    "why": "A container that destroys its elements before it reports itself empty lets a "
           "destructor that erases its own element destroy it a second time.",
    "kills": "ctest:invariant_sweep",
    "old": """    comp_size_.value = 0;
    detail::destroy_except(data(), end, dead);
""",
    "new": """    detail::destroy_except(data(), end, dead);
    comp_size_.value = 0;
""",
}
