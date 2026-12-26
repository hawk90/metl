"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_vector_try_insert_range_pos_harden_removed",
    "file": "include/metl/fixed_vector.hpp",
    "why": "try_insert(pos, first, last) at a position past end() on a full "
           "vector returns false instead of reporting the bad position.",
    "kills": "ctest:harden_floor_memory",
    "old": """        "before anything is written, so that a failure leaves contents unchanged");
    METL_HARDEN(pos >= begin() && pos <= end());""",
    "new": "        \"before anything is written, so that a failure leaves contents unchanged\");",
}
