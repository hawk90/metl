"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "any_invocable_assign_from_empty_keeps_target",
    "file": "include/metl/fixed_function.hpp",
    "why": "move-assigning an empty fixed_any_invocable keeps the old target instead of destroying it.",
    "kills": "ctest:fixed_function_state_pairs",
    "old": """  callable_storage& operator=(callable_storage&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    make_empty();
    take_from(other);
""",
    "new": """  callable_storage& operator=(callable_storage&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    if (!other.has_value()) {
      return *this;
    }
    make_empty();
    take_from(other);
""",
}
