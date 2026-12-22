"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_deque_pop_back_shrinks_last",
    "file": "include/metl/fixed_deque.hpp",
    "why": "pop_back destroys the element while size() still counts it, so its "
           "destructor finds itself in the deque.",
    "kills": "ctest:sequence_sweep",
    "old": """    --this->size_;  // shrink first, then destroy, as in pop_front
    this->storage_at(this->physical_index(this->size_)).~T();
""",
    "new": """    this->storage_at(this->physical_index(this->size_ - 1)).~T();
    --this->size_;
""",
}
