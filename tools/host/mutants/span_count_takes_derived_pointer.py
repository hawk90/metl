"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "span_count_takes_derived_pointer",
    "file": "include/metl/span.hpp",
    "why": "a span<Base> built from a Derived* and a count indexes by "
           "sizeof(Base) through Derived elements (#761).",
    "kills": "ctest:span",
    "old": """  span(U* ptr, size_type count) = delete;""",
    "new": """  span(U* ptr, size_type count, int) = delete;""",
}
