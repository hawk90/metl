"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_map swap (#722)
MUTANT = {
    "name": "unordered_map_swap_throw_leaves_dead_slot_occupied",
    "file": "include/metl/static_unordered_map.hpp",
    "why": "In a slot both tables hold, swap destroys this table's element but "
           "leaves the slot marked occupied; a throw moving the other element in "
           "makes swap's clear destroy the dead slot a second time.",
    "kills": "ctest:throwing_element",
    "old": """        slot_value(i)->~value_type();
        if constexpr (!swap_cannot_throw) {
          set_state(i, slot_state::empty);
        }""",
    "new": """        slot_value(i)->~value_type();""",
}
