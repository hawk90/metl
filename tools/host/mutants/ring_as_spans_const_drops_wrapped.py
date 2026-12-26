"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "ring_as_spans_const_drops_wrapped",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "the const as_spans leaves out the elements that wrapped (#823).",
    "kills": "ctest:ring_buffer_test",
    "old": """span<const T>(slots, size_ - run)};""",
    "new": """span<const T>(slots, 0)};""",
}
