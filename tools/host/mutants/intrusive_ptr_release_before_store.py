"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "intrusive_ptr_release_before_store",
    "file": "include/metl/intrusive_ptr.hpp",
    "why": "the old object is released before ptr_ takes its new value, so a "
           "destructor that reads the same intrusive_ptr sees the dying object (#755).",
    "kills": "ctest:intrusive_ptr_alias_test",
    "old": """    pointer old = ptr_;
    ptr_ = incoming;
    if (old != nullptr) {
      intrusive_ptr_release(old);
    }""",
    "new": """    pointer old = ptr_;
    if (old != nullptr) {
      intrusive_ptr_release(old);
    }
    ptr_ = incoming;""",
}
