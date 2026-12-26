"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_string_copy_forwards_only",
    "file": "include/metl/fixed_string.hpp",
    "why": "copying forwards overwrites the terminator before reading it, so "
           "appending a string's own bytes with their NUL ends in the wrong "
           "byte (#793).",
    "kills": "ctest:contract_edges_test",
    "old": """      std::memmove(destination, source, count);
""",
    "new": """      for (size_type i = 0; i != count; ++i) {
        destination[i] = source[i];
      }
""",
}
