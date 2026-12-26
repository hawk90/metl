"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "monotonic_buffer_refuses_exact_fill",
    "file": "include/metl/monotonic_buffer.hpp",
    "why": "a request for exactly the bytes left is refused, so the buffer's "
           "last byte can never be used (#755).",
    "kills": "ctest:monotonic_buffer_test",
    "old": """    if (padding > remaining() || bytes > (remaining() - padding)) {""",
    "new": """    if (padding > remaining() || bytes >= (remaining() - padding)) {""",
}
