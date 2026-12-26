"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_swap_value_not_restored",
    "file": "include/metl/expected.hpp",
    "why": "when moving the error throws during a swap, the value that was set aside "
           "is not put back, and the expected holds a destroyed one.",
    "kills": "ctest:engaged_sweep",
    "old": """        v.construct_value(static_cast<T&&>(tmp));  // restore v
""",
    "new": """""",
}
