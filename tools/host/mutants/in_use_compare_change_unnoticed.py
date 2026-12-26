"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "in_use_compare_change_unnoticed",
    "file": "include/metl/detail/in_use.hpp",
    "why": """An element's == or < that changes a container being compared is not noticed (#843).""",
    "kills": "ctest:element_code",
    "old": """    METL_HARDEN(left_seen_ == left_.changes);
    METL_HARDEN(right_seen_ == right_.changes);
""",
    "new": "",
}
