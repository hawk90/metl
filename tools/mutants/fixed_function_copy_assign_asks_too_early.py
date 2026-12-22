"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_function_copy_assign_asks_too_early",
    "file": "include/metl/fixed_function.hpp",
    "why": "copy assignment asks whether the source has a target before it destroys "
           "the old one, whose destructor may empty the source (#818).",
    "kills": "ctest:callable_sweep",
    "old": """  fixed_function_impl& operator=(const fixed_function_impl& other) {
    if (this == &other) {
      return *this;
    }
    reset();
    // Asked after the reset: a target it destroyed may have emptied `other`.
    if (other.has_value()) {
      other.ops_->copy(storage_ptr(), other.storage_ptr_const());
      ops_ = other.ops_;
    }
    return *this;
  }
""",
    "new": """  fixed_function_impl& operator=(const fixed_function_impl& other) {
    if (this == &other) {
      return *this;
    }
    const bool engaged = other.has_value();
    reset();
    // Asked after the reset: a target it destroyed may have emptied `other`.
    if (engaged) {
      other.ops_->copy(storage_ptr(), other.storage_ptr_const());
      ops_ = other.ops_;
    }
    return *this;
  }
""",
}
