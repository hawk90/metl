"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "chained_index_tag_from_low_bits",
    "file": "include/metl/detail/chained_index.hpp",
    "why": """the hash byte comes from the bits the bucket is chosen by, so it tells nothing apart within a bucket.""",
    "kills": "ctest:chained_index",
    "old": """hash >> ((sizeof(std::size_t) - 1U) * 8U)""",
    "new": """hash""",
}
