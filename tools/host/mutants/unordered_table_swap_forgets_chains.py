"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_table_swap_forgets_chains",
    "file": "include/metl/detail/chained_table.hpp",
    "why": """swap exchanges the elements but not which bucket leads to which slot, so lookups miss them.""",
    "kills": "ctest:container_swap",
    "old": """    index().swap_chains(other.index());
""",
    "new": """""",
}
