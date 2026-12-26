"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "monotonic_buffer_padding_past_remaining",
    "file": "include/metl/monotonic_buffer.hpp",
    "why": "padding larger than what is left is not refused: remaining() - padding "
           "wraps and the allocation returns a pointer past the buffer (#770).",
    "kills": "ctest:monotonic_buffer_test",
    "old": """    if (padding > remaining() || bytes > (remaining() - padding)) {""",
    "new": """    if (bytes > (remaining() - padding)) {""",
}
