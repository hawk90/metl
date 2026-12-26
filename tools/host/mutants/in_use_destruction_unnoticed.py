"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "in_use_destruction_unnoticed",
    "file": "include/metl/detail/in_use.hpp",
    "why": "DEBUG no longer notices element code that destroys the container running it, "
           "when the elements have no destructor of their own (#271).",
    "kills": "ctest:element_code",
    "old": """  ~in_use() {
    METL_HARDEN(running != element_code::any);""",
    "new": """  ~in_use() {""",
}
