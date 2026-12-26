"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "fixed_callable_refill_built_over",
    "file": "include/metl/fixed_function.hpp",
    "why": "an assignment builds over a target that the old one's destructor stored, and never destroys it (#833).",
    "kills": "ctest:callable_reentrancy",
    "old": """    while (ops_ != nullptr) {""",
    "new": """    if (ops_ != nullptr) {""",
}
