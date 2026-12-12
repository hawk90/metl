"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_set without exceptions (#770); the host build has them on.
MUTANT = {
    "name": "unordered_set_rebuild_misplaces_without_exceptions",
    "file": "include/metl/static_unordered_set.hpp",
    "why": "without exceptions, a rebuild with a hasher that may throw puts every key at bucket 0, where lookups miss it.",
    "kills": "qemu:cortex-m3:containers/static_unordered_set_test.cpp",
    "old": """#if METL_NO_EXCEPTIONS
      return bucket_index(carry.ref());""",
    "new": """#if METL_NO_EXCEPTIONS
      return 0;""",
}
