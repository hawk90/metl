"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_map_emplace_capacity_harden_removed",
    "file": "include/metl/static_unordered_map.hpp",
    "why": """try_emplace of a new key into a full container aborts instead of returning {end(), false} (#579).""",
    "kills": "ctest:static_unordered_map_test",
    "old": """      if (table_.key_equal_size.value >= Capacity) {
        return {end(), false};
      }
      index = construct_new(hash, std::forward<K>(key), std::forward<V>(value));
      return {iterator(this, index, detail::at_slot), true};
    }
  }

  /// @brief Insert @p key/@p value if @p key is absent.
""",
    "new": """      index = construct_new(hash, std::forward<K>(key), std::forward<V>(value));
      return {iterator(this, index, detail::at_slot), true};
    }
  }

  /// @brief Insert @p key/@p value if @p key is absent.
""",
}
