"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "chained_index_reset_keeps_used",
    "file": "include/metl/detail/chained_index.hpp",
    "why": """a container emptied after a failed move or swap has forgotten which slots are free, so it holds fewer elements than its capacity.""",
    "kills": "ctest:chained_index",
    "old": """    used_ = first_unused;
    live_""",
    "new": """    live_""",
}
