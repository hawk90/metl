"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_map_transparent_erase_takes_all",
    "file": "include/metl/flat_map.hpp",
    "why": "erase of a key of another type takes every match, not one (#785).",
    "kills": "ctest:associative_erase_key_test",
    "old": """    erase_at(index);
    return true;
  }

  /// @brief Insert @p key/@p value only if""",
    "new": """    do {
      erase_at(index);
    } while (index < table_.comp_size.value && !precedes(key, data()[index].key));
    return true;
  }

  /// @brief Insert @p key/@p value only if""",
}
