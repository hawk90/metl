"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "handle_pool_clear_one_pass",
    "file": "include/metl/handle_pool.hpp",
    "why": "clear() makes one pass, so an object a destructor emplaces into a slot "
           "the pass already cleared outlives clear() and the pool (#746).",
    "kills": "ctest:pool_reentrancy_test",
    "old": """          release(i);
          ended = true;""",
    "new": """          release(i);""",
}
