"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "project_hardening_not_compared",
    "file": "include/metl/detail/abi.hpp",
    "why": "a translation unit takes another hardening level than the build set for the "
           "project, and nothing says so (#679).",
    "kills": "tool:tools/host/check_compile_fail.py --cxx clang++",
    "old": """#elif METL_HARDENING != METL_PROJECT_HARDENING""",
    "new": """#elif 0""",
}
