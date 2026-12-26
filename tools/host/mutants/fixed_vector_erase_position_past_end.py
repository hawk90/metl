"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_vector_erase_position_past_end",
    "file": "include/metl/fixed_vector.hpp",
    "why": "when a destructor run by erase clears the vector, erase returns the "
           "old position, past end() (#795).",
    "kills": "ctest:sequence_reentrancy",
    "old": """      return begin() + (index < size_ ? index : size_);""",
    "new": """      return begin() + index;""",
}
