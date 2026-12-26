"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "object_pool_live_before_ctor",
    "file": "include/metl/object_pool.hpp",
    "why": "the slot is live while T's constructor runs, so a clear() from it "
           "destroys the half-built object and frees its slot (#745).",
    "kills": "ctest:pool_reentrancy_test",
    "old": """    ++size_;
    release_on_unwind claim{this, i};""",
    "new": """    live_.set(i);
    ++size_;
    release_on_unwind claim{this, i};""",
}
