"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_vector_swap_shrinks_last",
    "file": "include/metl/fixed_vector.hpp",
    "why": "swap destroys the longer vector's tail while size() still counts it, "
           "so a destructor that removes elements destroys them twice (#814).",
    "kills": "ctest:sequence_sweep",
    "old": """        --longer.size_;  // shrink first, then destroy, as in pop_back
        longer.destroy_element(longer.size_);
""",
    "new": """        longer.destroy_element(longer.size_ - 1);
        --longer.size_;
""",
}
