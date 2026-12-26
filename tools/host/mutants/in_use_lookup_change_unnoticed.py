"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "in_use_lookup_change_unnoticed",
    "file": "include/metl/detail/in_use.hpp",
    "why": """A comparator or hasher that changes the container during a lookup is not noticed (#843).""",
    "kills": "ctest:element_code",
    "old": """METL_HARDEN(name == (object).in_use_state.changes);""",
    "new": """static_cast<void>(name);""",
}
