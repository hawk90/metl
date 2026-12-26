"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "in_use_forbids_nested_removal",
    "file": "include/metl/detail/in_use.hpp",
    "why": """The destructor of a removed element may no longer remove others, the one exception to the rule (#843).""",
    "kills": "ctest:element_code",
    "old": """  void removes() noexcept {
    METL_HARDEN(running != element_code::any);
""",
    "new": """  void removes() noexcept {
    METL_HARDEN(running == element_code::none);
""",
}
