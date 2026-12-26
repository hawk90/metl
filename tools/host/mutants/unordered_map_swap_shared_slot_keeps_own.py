"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_swap_shared_slot_keeps_own",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """In a slot both maps hold, this map's slot is rebuilt from its own element instead of the other map's, so the other element is lost.""",
    "kills": "ctest:container_swap",
    "old": """(table_.storage.items[i].addr())
            value_type(static_cast<value_type&&>(*other.table_.slot_value(i)));""",
    "new": """(table_.storage.items[i].addr())
            value_type(static_cast<value_type&&>(spare.storage.ref()));""",
}
