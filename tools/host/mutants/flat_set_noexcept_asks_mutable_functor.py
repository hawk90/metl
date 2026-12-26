"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_noexcept_asks_mutable_functor",
    "file": "include/metl/flat_set.hpp",
    "why": "compare_cannot_throw asks about the non-const call operator, so a const "
           "one that throws terminates a lookup (#794).",
    "kills": "ctest:throwing_element_test",
    "old": """      detail::nothrow_binary_call_v<const Compare, const K&, const value_type&> &&
      detail::nothrow_binary_call_v<const Compare, const value_type&, const K&>;""",
    "new": """      detail::nothrow_binary_call_v<Compare, const K&, const value_type&> &&
      detail::nothrow_binary_call_v<Compare, const value_type&, const K&>;""",
}
