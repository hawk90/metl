"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "versioned_handle_issued_zero_unchecked",
    "file": "include/metl/versioned_handle.hpp",
    "why": "the issuing constructor accepts generation 0 in a debug build, so an "
           "issuer bug builds a non-canonical null handle unnoticed (#770).",
    "kills": "ctest:versioned_handle_test",
    "old": """    METL_DASSERT(generation != 0);""",
    "new": """    METL_DASSERT(generation != 0 || true);""",
}
