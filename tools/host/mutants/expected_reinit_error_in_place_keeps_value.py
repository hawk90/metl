"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

# metl::expected without exceptions (#770); the host build has them on.
MUTANT = {
    "name": "expected_reinit_error_in_place_keeps_value",
    "file": "include/metl/expected.hpp",
    "why": "without exceptions, switching a value to a pinned error builds the error without destroying the value.",
    "kills": "qemu:cortex-m3:vocab/expected_test.cpp",
    "old": """#if METL_NO_EXCEPTIONS
      state_ = detail::expected_state::switching;
      value_ptr()->~T();
      construct_error(std::forward<Args>(args)...);
#else""",
    "new": """#if METL_NO_EXCEPTIONS
      state_ = detail::expected_state::switching;
      construct_error(std::forward<Args>(args)...);
#else""",
}
