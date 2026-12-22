"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "static_unordered_set_noexcept_asks_mutable_hasher",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "lookup_cannot_throw asks about the non-const call operator of the "
           "hasher, so a const one that throws terminates a lookup (#794).",
    "kills": "ctest:throwing_element_test",
    "old": """      detail::nothrow_unary_call_v<const Hash, const K&> &&""",
    "new": """      detail::nothrow_unary_call_v<Hash, const K&> &&""",
}
