"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "arena_ctor_throw_stays_busy",
    "file": "include/metl/arena_allocator.hpp",
    "why": "a constructor that throws leaves its record marked busy, so every "
           "later reset stops there and the arena never empties (#745).",
    "kills": "ctest:pool_reentrancy_test",
    "old": """        record.payload_offset = payload_;
""",
    "new": "",
}
