"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "ring_swap_ignores_removed_elements",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "swap counts the common elements once, so after a destructor removed "
           "some it asks for one past the end (#815).",
    "kills": "ctest:sequence_sweep",
    "old": """    for (size_type i = 0; i < size_ && i < other.size_; ++i) {
""",
    "new": """    for (size_type i = 0, n = size_ < other.size_ ? size_ : other.size_; i < n; ++i) {
""",
}
