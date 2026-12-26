"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_move_assign_needs_nothrow_assign",
    "file": "include/metl/flat_set.hpp",
    "why": "move assignment reports noexcept(false) for a key whose move assignment "
           "can throw, although it only move-constructs elements (#752).",
    "kills": "ctest:flat_set_test",
    "old": """                      3> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                         detail::functor_nothrow_move_assignable_v<Compare>) {""",
    "new": """                      3> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                         std::is_nothrow_move_assignable_v<value_type> &&
                                         detail::functor_nothrow_move_assignable_v<Compare>) {""",
}
