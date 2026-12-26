"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

# metl::expected without exceptions (#770); the host build has them on.
MUTANT = {
    "name": "expected_reinit_value_in_place_keeps_error",
    "file": "include/metl/expected.hpp",
    "why": "without exceptions, switching an error to a pinned value builds the value without destroying the error.",
    "kills": "qemu:cortex-m3:vocab/expected_test.cpp",
    "old": """#if METL_NO_EXCEPTIONS
      state_ = detail::expected_state::switching;
      error_ptr()->~E();
      construct_value(std::forward<Args>(args)...);
#else""",
    "new": """#if METL_NO_EXCEPTIONS
      state_ = detail::expected_state::switching;
      construct_value(std::forward<Args>(args)...);
#else""",
}
