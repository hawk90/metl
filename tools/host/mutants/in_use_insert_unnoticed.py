"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "in_use_insert_unnoticed",
    "file": "include/metl/detail/in_use.hpp",
    "why": """Element code inserts into the container running it and nothing stops it (#843).""",
    "kills": "ctest:element_code",
    "old": """    METL_HARDEN(running == element_code::none);
""",
    "new": """""",
}
