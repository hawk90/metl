"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "any_invocable_move_assign_asks_too_early",
    "file": "include/metl/fixed_function.hpp",
    "why": "move assignment asks whether the source has a target before it destroys the old one, whose destructor may empty the source (#818).",
    "kills": "ctest:callable_sweep",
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
    const bool engaged = other.has_value();
    make_empty();
    if (engaged) {
      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.reset();
    }
""",
}
