"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_set clear (#801)
MUTANT = {
    "name": "unordered_set_clear_keeps_tombstones",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "clear() leaves the tombstones it made, so a later miss probes the whole table.",
    "kills": "ctest:removal_reentrancy",
    "old": """    tombstone_.reset();
    hash_tombstones_.value = 0;
  }

  /// @brief Swaps""",
    "new": """    hash_tombstones_.value = 0;
  }

  /// @brief Swaps""",
}
