"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_deque_pop_back_shrinks_last",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "pop_back destroys the element while size() still counts it, so its "
           "destructor finds itself in the deque.",
    "kills": "ctest:sequence_sweep",
    "old": """    --size_;  // shrink first, then destroy, as in pop_front
    storage_at(physical_index(size_)).~T();
""",
    "new": """    storage_at(physical_index(size_ - 1)).~T();
    --size_;
""",
}
