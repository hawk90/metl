"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "arena_alignment_harden_removed",
    "file": "include/metl/detail/align.hpp",
    "why": "a non-power-of-two alignment reaches the bit mask at METL_HARDENING_NONE.",
    "kills": "ctest:harden_floor_memory",
    "old": """  METL_HARDEN(power_of_two);
""",
    "new": """  static_cast<void>(power_of_two);
""",
}
