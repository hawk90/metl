"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_emplace_pinned_throw_no_restore",
    "file": "include/metl/expected.hpp",
    "why": "when the constructor of a non-movable T throws, the previous "
           "error is destroyed and never restored.",
    "kills": "ctest:expected_regression",
    "old": """        detail::restore_backup(error_ptr(), backup);  // restore the previous state""",
    "new": """        static_cast<void>(backup);  // restore the previous state""",
}
