"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_string_compare_array_unbounded",
    "file": "include/metl/fixed_string.hpp",
    "why": "comparing a fixed_string with an unterminated char[N] reads past "
           "the array, so a lookup with a fixed-width field key misses (#726).",
    "kills": "ctest:associative_find",
    "old": """      if (i == bound || text[i] == '\\0') {""",
    "new": """      if (text[i] == '\\0') {""",
}
