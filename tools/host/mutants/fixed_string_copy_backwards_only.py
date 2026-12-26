"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_string_copy_backwards_only",
    "file": "include/metl/fixed_string.hpp",
    "why": "copying backwards corrupts a source that starts after the "
           "destination, such as a suffix appended after clear() (#793).",
    "kills": "ctest:contract_edges_test",
    "old": """      std::memmove(destination, source, count);
""",
    "new": """      for (size_type i = count; i != 0; --i) {
        destination[i - 1] = source[i - 1];
      }
""",
}
