"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "object_pool_one_byte_links_at_256",
    "file": "include/metl/object_pool.hpp",
    "why": '256 slots link in one byte, so the last link wraps to "none" and a slot is lost (#757).',
    "kills": "ctest:object_pool",
    "old": """Capacity <= 0xFFU""",
    "new": """Capacity <= 0x100U""",
}
