"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "chained_index_tag_never_differs",
    "file": "include/metl/detail/chained_index.hpp",
    "why": """the stored hash byte is not compared, so a lookup compares keys whose hash already tells them apart.""",
    "kills": "ctest:chained_index",
    "old": """return tags_[slot] == tag_of(hash);""",
    "new": """return tags_[slot] == tag_of(hash) || true;""",
}
