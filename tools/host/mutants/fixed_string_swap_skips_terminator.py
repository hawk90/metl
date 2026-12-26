"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_string_swap_skips_terminator",
    "file": "include/metl/fixed_string.hpp",
    "why": "swap stops before the longer string's terminator, so the shorter "
           "side's stale byte follows the swapped-in text in c_str() (#755).",
    "kills": "ctest:fixed_string_test",
    "old": """    for (size_type i = 0; i <= through; ++i) {""",
    "new": """    for (size_type i = 0; i < through; ++i) {""",
}
