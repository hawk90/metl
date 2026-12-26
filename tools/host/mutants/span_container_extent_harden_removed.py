"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "span_container_extent_harden_removed",
    "file": "include/metl/span.hpp",
    "why": "a fixed extent over a smaller container reports more elements "
           "than exist.",
    "kills": "ctest:harden_floor_memory",
    "old": "    METL_HARDEN(container.size() == Extent);",
    "new": "",
}
