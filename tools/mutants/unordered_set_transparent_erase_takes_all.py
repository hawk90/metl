"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_transparent_erase_takes_all",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "erase of a key of another type takes every match, not one (#785).",
    "kills": "ctest:associative_erase_key_test",
    "old": """    destroy_at(index);
    return true;
  }

  // ---- Modifiers ----""",
    "new": """    for (size_type next = index; next != npos; next = find_existing_index(key)) {
      destroy_at(next);
    }
    return true;
  }

  // ---- Modifiers ----""",
}
