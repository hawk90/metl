"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::static_unordered_map without exceptions (#770); the host build has them on.
MUTANT = {
    "name": "unordered_map_rebuild_misplaces_without_exceptions",
    "file": "include/metl/static_unordered_map.hpp",
    "why": "without exceptions, a rebuild with a hasher that may throw puts every element at bucket 0, where lookups miss it.",
    "kills": "qemu:cortex-m3:containers/static_unordered_map_test.cpp",
    "old": """#if METL_NO_EXCEPTIONS
      return bucket_index(carry.ptr()->key);""",
    "new": """#if METL_NO_EXCEPTIONS
      return 0;""",
}
