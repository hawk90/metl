"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_vector_range_erase_copies",
    "file": "include/metl/fixed_vector.hpp",
    "why": "erasing a range closes the gap by copying the later elements instead of moving them.",
    "kills": "ctest:fixed_vector_test",
    "old": "      data()[i - erase_count] = static_cast<T&&>(data()[i]);",
    "new": "      data()[i - erase_count] = data()[i];",
}
