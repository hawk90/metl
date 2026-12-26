"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_table_noexcept_asks_mutable_hasher",
    "file": "include/metl/detail/chained_table.hpp",
    "why": "lookup_cannot_throw asks about the non-const call operator of the "
           "hasher, so a const one that throws terminates a lookup (#794).",
    "kills": "ctest:throwing_element_test",
    "old": """  static constexpr bool lookup_cannot_throw = nothrow_unary_call_v<const Hash, const K&> &&
                                              nothrow_binary_call_v<const KeyEqual, const Key&, const K&>;""",
    "new": """  static constexpr bool lookup_cannot_throw = nothrow_unary_call_v<Hash, const K&> &&
                                              nothrow_binary_call_v<const KeyEqual, const Key&, const K&>;""",
}
