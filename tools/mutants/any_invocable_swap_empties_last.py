"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "any_invocable_swap_empties_last",
    "file": "include/metl/fixed_function.hpp",
    "why": "swap destroys the target it moved from while the wrapper still has it, "
           "so a destructor that resets the wrapper destroys it twice (#819).",
    "kills": "ctest:callable_sweep",
    "old": """  void swap(fixed_any_invocable_impl& other) noexcept {
    if (this == &other) {
      return;
    }
    // Three moves, each of which empties its source before ending the target
    // left there: that target's destructor may look at or reset either wrapper.
    fixed_any_invocable_impl held(static_cast<fixed_any_invocable_impl&&>(*this));
    *this = static_cast<fixed_any_invocable_impl&&>(other);
    other = static_cast<fixed_any_invocable_impl&&>(held);
  }
""",
    "new": """  void swap(fixed_any_invocable_impl& other) noexcept {
    if (this == &other) {
      return;
    }
    if (has_value() && !other.has_value()) {
      ops_->move(other.storage_ptr(), storage_ptr());
      other.ops_ = ops_;
      ops_->destroy(storage_ptr());
      ops_ = nullptr;
      return;
    }
    // Three moves, each of which empties its source before ending the target
    // left there: that target's destructor may look at or reset either wrapper.
    fixed_any_invocable_impl held(static_cast<fixed_any_invocable_impl&&>(*this));
    *this = static_cast<fixed_any_invocable_impl&&>(other);
    other = static_cast<fixed_any_invocable_impl&&>(held);
  }
""",
}
