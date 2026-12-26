"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "in_use_removal_unnoticed",
    "file": "include/metl/detail/in_use.hpp",
    "why": """Element code other than a removed element's destructor removes from the container running it and nothing stops it (#843).""",
    "kills": "ctest:element_code",
    "old": """  void removes() noexcept {
    METL_HARDEN(running != element_code::any);
""",
    "new": """  void removes() noexcept {
""",
}
