"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_map swap (#722)
MUTANT = {
    "name": "unordered_map_swap_throw_leaves_dead_slot_live",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """In a slot both maps hold, swap destroys this map's element but leaves the slot live; a throw moving the other element in then destroys the dead slot a second time.""",
    "kills": "ctest:throwing_element",
    "old": """        spare.take(*slot_value(i));
        index().set_live(i, false);
""",
    "new": """        spare.take(*slot_value(i));
""",
}
