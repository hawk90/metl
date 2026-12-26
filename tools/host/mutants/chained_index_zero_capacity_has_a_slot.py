"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "chained_index_zero_capacity_has_a_slot",
    "file": "include/metl/detail/chained_index.hpp",
    "why": "a container of capacity 0 hands out its placeholder slot, so operator[] stores an element in it.",
    "kills": "ctest:chained_index",
    "old": """first_unused = Capacity == 0 ? 1 : 0;""",
    "new": """first_unused = 0;""",
}
