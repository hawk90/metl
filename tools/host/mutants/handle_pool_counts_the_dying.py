"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "handle_pool_counts_the_dying",
    "file": "include/metl/handle_pool.hpp",
    "why": "the object is still counted while its destructor runs, so size() there "
           "names one more object than is alive.",
    "kills": "ctest:pool_sweep",
    "old": """    --size_;

    slot_ptr(index)->~T();
""",
    "new": """
    slot_ptr(index)->~T();
    --size_;
""",
}
