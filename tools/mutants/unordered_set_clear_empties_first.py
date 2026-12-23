"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_clear_empties_first",
    "file": "include/metl/static_unordered_set.hpp",
    "why": """clear() forgets every element before it destroys the first one, so a destructor that looks up the elements still there misses them (#801).""",
    "kills": "ctest:removal_reentrancy",
    "old": """    // One at a time, as erase does: a destructor may look up or erase the
    // elements still here.
    for (size_type bucket = 0; bucket < bucket_count; ++bucket) {
      link* const head = index().head(bucket);
      while (*head != link::none) {
        destroy_at(head);
      }
    }
""",
    "new": """    destroy_slots(forget_all());
""",
}
