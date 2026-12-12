"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_vector_erase_empty_range_shifts",
    "file": "include/metl/fixed_vector.hpp",
    "why": "erase(first, first) shifts every later element onto itself, and a "
           "self-move-assigned std::string is left empty (#755).",
    "kills": "ctest:fixed_vector_test",
    "old": """    if (erase_count == 0) {
      return begin() + first_index;
    }
    asan_unpoison_all_();""",
    "new": """    asan_unpoison_all_();""",
}
