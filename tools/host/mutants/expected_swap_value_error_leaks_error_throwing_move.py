"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_swap_value_error_leaks_error_throwing_move",
    "file": "include/metl/expected.hpp",
    "why": "value<->error swap, when only T is nothrow-movable: the old "
           "error is overwritten, not destroyed.",
    "kills": "ctest:expected_test",
    "old": """      e.error_ptr()->~E();
      e.construct_value(static_cast<T&&>(tmp));""",
    "new": """      e.construct_value(static_cast<T&&>(tmp));""",
}
