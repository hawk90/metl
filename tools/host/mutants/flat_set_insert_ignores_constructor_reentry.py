"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_insert_ignores_constructor_reentry",
    "file": "include/metl/flat_set.hpp",
    "why": "an element constructor that inserts into the set leaves a stale position, and the shift runs past the storage (#839).",
    "kills": "ctest:constructor_reentry",
    "old": """    METL_HARDEN(table_.comp_size.value == size_before);
    insert_shifting(""",
    "new": """    static_cast<void>(size_before);
    insert_shifting(""",
}
