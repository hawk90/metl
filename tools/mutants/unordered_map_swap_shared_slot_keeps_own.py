"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_map swap (#348, #722)
MUTANT = {
    "name": "unordered_map_swap_shared_slot_keeps_own",
    "file": "include/metl/static_unordered_map.hpp",
    "why": "In a slot both tables hold, this table's slot is rebuilt from its own "
           "element instead of the other table's, so the other element is lost.",
    "kills": "ctest:container_swap",
    "old": """        ::new (storage_.items[i].addr()) value_type(static_cast<value_type&&>(*other.slot_value(i)));""",
    "new": """        ::new (storage_.items[i].addr()) value_type(static_cast<value_type&&>(held));""",
}
