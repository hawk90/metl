"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_swap_throw_leaves_dead_slot_live",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """In a slot both maps hold, swap destroys this map's element but leaves the slot live; a throw moving the other element in then destroys the dead slot a second time.""",
    "kills": "ctest:throwing_element",
    "old": """        spare.take(*table_.slot_value(i));
        table_.index().set_live(i, false);
""",
    "new": """        spare.take(*table_.slot_value(i));
""",
}
