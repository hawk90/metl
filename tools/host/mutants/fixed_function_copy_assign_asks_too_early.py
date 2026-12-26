"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_function_copy_assign_asks_too_early",
    "file": "include/metl/fixed_function.hpp",
    "why": "copy assignment asks whether the source has a target before it destroys the old one, whose destructor may empty the source (#818).",
    "kills": "ctest:callable_sweep",
    "old": """    this->make_empty();
    // Asked after that: a target it destroyed may have emptied `other`.
    copy_from(other);
""",
    "new": """    const bool engaged = other.has_value();
    this->make_empty();
    if (engaged) {
      other.ops_->copy(this->storage_ptr(), other.storage_ptr_const());
      this->ops_ = other.ops_;
    }
""",
}
