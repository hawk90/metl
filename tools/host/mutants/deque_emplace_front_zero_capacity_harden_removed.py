"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "deque_emplace_front_zero_capacity_harden_removed",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "emplace_front on a full zero-capacity deque returns front(), a "
           "reference to no object, at METL_HARDENING_NONE.",
    "kills": "ctest:harden_floor_memory",
    "old": "      METL_HARDEN(size_ > 0);\n      return front();",
    "new": "      return front();",
}
