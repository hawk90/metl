"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "arena_ctor_record_not_busy",
    "file": "include/metl/arena_allocator.hpp",
    "why": "the record of the object being built is not marked busy, so a reset "
           "from T's constructor releases its storage and the next allocation is "
           "handed the live object (#745).",
    "kills": "ctest:pool_reentrancy_test",
    "old": """      record.payload_offset = busy;
      store_record(record_end, record);
      unmark_on_unwind""",
    "new": """      store_record(record_end, record);
      unmark_on_unwind""",
}
