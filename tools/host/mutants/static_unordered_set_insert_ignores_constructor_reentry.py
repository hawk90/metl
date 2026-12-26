"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "static_unordered_set_insert_ignores_constructor_reentry",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "an element constructor that inserts into the set takes the slot the outer element is built in (#839).",
    "kills": "ctest:constructor_reentry",
    "old": """      METL_HARDEN(!table_.index().is_live(slot));
""",
    "new": """      static_cast<void>(slot);
""",
}
