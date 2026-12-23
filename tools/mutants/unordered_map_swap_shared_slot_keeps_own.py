"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_map swap (#348, #722)
MUTANT = {
    "name": "unordered_map_swap_shared_slot_keeps_own",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """In a slot both maps hold, this map's slot is rebuilt from its own element instead of the other map's, so the other element is lost.""",
    "kills": "ctest:container_swap",
    "old": """(storage_.items[i].addr()) value_type(static_cast<value_type&&>(*other.slot_value(i)));""",
    "new": """(storage_.items[i].addr()) value_type(static_cast<value_type&&>(spare.storage.ref()));""",
}
