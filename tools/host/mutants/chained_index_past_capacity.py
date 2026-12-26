"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "chained_index_past_capacity",
    "file": "include/metl/detail/chained_index.hpp",
    "why": """operator[] of a new key in a full map builds it past the last slot, at METL_HARDENING_NONE (#579).""",
    "kills": "ctest:harden_floor_memory",
    "old": """    METL_HARDEN(slot < slot_count);
""",
    "new": """""",
}
