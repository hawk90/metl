"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "span_pair_takes_derived_first",
    "file": "include/metl/span.hpp",
    "why": "a span<Base> built from a Derived* first and a Base* last indexes "
           "by sizeof(Base) through Derived elements (#761).",
    "kills": "ctest:span",
    "old": """  span(U* first, Last last) = delete;""",
    "new": """  span(U* first, Last last, int) = delete;""",
}
