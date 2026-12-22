"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_map recovery (#803)
MUTANT = {
    "name": "unordered_map_discard_empties_last",
    "file": "include/metl/static_unordered_map.hpp",
    "why": "A container that destroys its elements before it reports itself empty lets a "
           "destructor that erases its own element destroy it a second time.",
    "kills": "ctest:invariant_sweep",
    "old": """    initialize_states();
    key_equal_size_.value = 0;
    for (size_type i = held.find_next_set(0); i < bucket_count; i = held.find_next_set(i + 1)) {
      slot_value(i)->~value_type();
    }
""",
    "new": """    for (size_type i = held.find_next_set(0); i < bucket_count; i = held.find_next_set(i + 1)) {
      slot_value(i)->~value_type();
    }
    initialize_states();
    key_equal_size_.value = 0;
""",
}
