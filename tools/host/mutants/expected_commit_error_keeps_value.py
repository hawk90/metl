"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

# metl::expected without exceptions (#770); the host build has them on.
MUTANT = {
    "name": "expected_commit_error_keeps_value",
    "file": "include/metl/expected.hpp",
    "why": "without exceptions, switching a value to an error whose move may throw never destroys the value.",
    "kills": "qemu:cortex-m3:vocab/expected_test.cpp",
    "old": """#if METL_NO_EXCEPTIONS
      state_ = detail::expected_state::switching;
      value_ptr()->~T();
      construct_error(std::move(incoming));
#else""",
    "new": """#if METL_NO_EXCEPTIONS
      state_ = detail::expected_state::switching;
      construct_error(std::move(incoming));
#else""",
}
