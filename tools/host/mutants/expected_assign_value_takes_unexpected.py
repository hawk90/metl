"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_assign_value_takes_unexpected",
    "file": "include/metl/expected.hpp",
    "why": "assigning a non-const unexpected to an expected whose T is built "
           "from anything stores a value instead of the error (#747).",
    "kills": "ctest:expected_test",
    "old": """                                        !detail::is_metl_unexpected<std::decay_t<U>>::value &&
""",
    "new": "",
}
