"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "chained_index_inconsistent_hash_unchecked",
    "file": "include/metl/detail/chained_index.hpp",
    "why": """erase(iterator) with a hasher that answers differently for the same key takes the end of a chain for its element instead of aborting.""",
    "kills": "ctest:chained_index",
    "old": """      // chain, whose slot_of is npos.
      METL_HARDEN(slot_of(*at) < slot_count);
""",
    "new": """      if (*at == link::none) {
        return at;
      }
""",
}
