"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::flat_set without exceptions (#770); the host build has them on.
MUTANT = {
    "name": "flat_set_erase_throwing_move_leaks_source",
    "file": "include/metl/flat_set.hpp",
    "why": "without exceptions, erasing with an element whose move may throw never destroys the moved-from elements.",
    "kills": "qemu:cortex-m3:containers/flat_set_test.cpp",
    "old": """        for (; i + 1 < comp_size_.value; ++i) {
          ::new (slot_address(i)) value_type(static_cast<value_type&&>(data()[i + 1]));
          data()[i + 1].~value_type();""",
    "new": """        for (; i + 1 < comp_size_.value; ++i) {
          ::new (slot_address(i)) value_type(static_cast<value_type&&>(data()[i + 1]));""",
}
