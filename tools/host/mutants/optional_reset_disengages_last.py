"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "optional_reset_disengages_last",
    "file": "include/metl/optional.hpp",
    "why": "the value is destroyed while the optional still reads as engaged, so a "
           "destructor that calls reset() destroys it twice.",
    "kills": "ctest:engaged_sweep",
    "old": """    engaged = false;
    detail::destroy_at(data());
""",
    "new": """    detail::destroy_at(data());
    engaged = false;
""",
}
