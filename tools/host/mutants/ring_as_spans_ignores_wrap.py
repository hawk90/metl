"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "ring_as_spans_ignores_wrap",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "as_spans puts every element in the first span, which then runs past the storage (#823).",
    "kills": "ctest:ring_buffer_test",
    "old": """    return size_ < room ? size_ : room;""",
    "new": """    return (void)room, size_;""",
}
