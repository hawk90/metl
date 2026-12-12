"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_rebuilds_throwing_move",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "static_unordered_set runs the in-place rebuild for a key whose move may "
           "throw, where a throw half way would leave the table unrecoverable (#770).",
    "kills": "ctest:static_unordered_set_test",
    "old": """    if (rebuild_cannot_throw && hash_tombstones_.value > bucket_count / 8) {""",
    "new": """    if (hash_tombstones_.value > bucket_count / 8) {""",
}
