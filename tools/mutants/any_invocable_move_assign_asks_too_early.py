"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "any_invocable_move_assign_asks_too_early",
    "file": "include/metl/fixed_function.hpp",
    "why": "move assignment asks whether the source has a target before it destroys "
           "the old one, whose destructor may empty the source (#818).",
    "kills": "ctest:callable_sweep",
    "old": """  fixed_any_invocable_impl& operator=(fixed_any_invocable_impl&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    reset();
    // Asked after the reset: a target it destroyed may have emptied `other`.
    if (other.has_value()) {
      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.reset();
    }
    return *this;
  }
""",
    "new": """  fixed_any_invocable_impl& operator=(fixed_any_invocable_impl&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    const bool engaged = other.has_value();
    reset();
    // Asked after the reset: a target it destroyed may have emptied `other`.
    if (engaged) {
      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.reset();
    }
    return *this;
  }
""",
}
