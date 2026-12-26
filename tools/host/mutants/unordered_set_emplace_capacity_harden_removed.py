"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_emplace_capacity_harden_removed",
    "file": "include/metl/static_unordered_set.hpp",
    "why": """try_emplace of a new key into a full container aborts instead of returning {end(), false} (#579).""",
    "kills": "ctest:static_unordered_set_test",
    "old": """      if (table_.key_equal_size.value >= Capacity) {
        return {end(), false};
      }
      index = construct_new(hash, std::forward<K>(key));
      return {iterator(this, index, detail::at_slot), true};
    }
  }

  /// @brief Insert @p key if it is absent.
""",
    "new": """      index = construct_new(hash, std::forward<K>(key));
      return {iterator(this, index, detail::at_slot), true};
    }
  }

  /// @brief Insert @p key if it is absent.
""",
}
