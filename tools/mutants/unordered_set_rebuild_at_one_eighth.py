"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "unordered_set_rebuild_at_one_eighth",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "static_unordered_set rebuilds AT one eighth of the table instead of past it; unordered_reclaim_test only asserted that a rebuild happens (#755).",
    "kills": "ctest:unordered_reclaim_test",
    "old": "hash_tombstones_.value > bucket_count / 8)",
    "new": "hash_tombstones_.value >= bucket_count / 8)",
}
