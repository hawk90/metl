"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::flat_set move (#802)
MUTANT = {
    "name": "flat_set_move_throw_keeps_source",
    "file": "include/metl/flat_set.hpp",
    "why": "A move that throws part-way leaves moved-from elements in the source, which "
           "are no longer where their value belongs.",
    "kills": "ctest:throwing_element",
    "old": """    const detail::clear_on_exit<flat_set> emptied(other);
    for (size_type i = 0; i < other.comp_size_.value; ++i) {
      ::new (slot_address(comp_size_.value)) value_type(static_cast<value_type&&>(other.data()[i]));
      ++comp_size_.value;
    }
""",
    "new": """    for (size_type i = 0; i < other.comp_size_.value; ++i) {
      ::new (slot_address(comp_size_.value)) value_type(static_cast<value_type&&>(other.data()[i]));
      ++comp_size_.value;
    }
    other.clear();
""",
}
