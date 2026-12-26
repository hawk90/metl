"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_table_swap_leaks_moved",
    "file": "include/metl/detail/chained_table.hpp",
    "why": """An element in a slot only one set holds is moved across but the moved-from object is never destroyed.""",
    "kills": "ctest:throwing_element",
    "old": """        to.index().set_live(i, true);
        from.slot_value(i)->~Value();""",
    "new": """        to.index().set_live(i, true);""",
}
