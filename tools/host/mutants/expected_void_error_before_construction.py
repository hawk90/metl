"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_void_error_before_construction",
    "file": "include/metl/expected.hpp",
    "why": "copy assignment names the error before it is built, so a copy that "
           "throws leaves the expected holding an error that never existed.",
    "kills": "ctest:engaged_sweep",
    "old": """        construct_error(*other.error_ptr());
        state_ = expected_state::error;
""",
    "new": """        state_ = expected_state::error;
        construct_error(*other.error_ptr());
""",
}
