"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "align_padding_off_by_a_step",
    "file": "include/metl/detail/align.hpp",
    "why": "an address that is already aligned is padded by a whole step.",
    "kills": "ctest:monotonic_buffer",
    "old": """std::uintptr_t{0} - reinterpret_cast<std::uintptr_t>(address)) &
         (alignment - 1);""",
    "new": """std::uintptr_t{0} - reinterpret_cast<std::uintptr_t>(address) - 1) %
             alignment + 1;""",
}
