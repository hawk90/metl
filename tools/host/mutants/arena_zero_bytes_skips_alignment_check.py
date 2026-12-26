"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "arena_zero_bytes_skips_alignment_check",
    "file": "include/metl/arena_allocator.hpp",
    "why": "an empty request returns null before the alignment is checked, hiding a caller bug.",
    "kills": "ctest:harden_floor_memory",
    "old": """    const size_type padding = detail::padding_to_align(storage_ + offset_, alignment);
    if (bytes == 0) {
      return nullptr;
    }
""",
    "new": """    if (bytes == 0) {
      return nullptr;
    }
    const size_type padding = detail::padding_to_align(storage_ + offset_, alignment);
""",
}
