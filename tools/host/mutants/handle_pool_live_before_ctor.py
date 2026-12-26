"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "handle_pool_live_before_ctor",
    "file": "include/metl/handle_pool.hpp",
    "why": "the generation turns odd before T's constructor runs, so a clear() "
           "from it destroys the half-built object and frees its slot (#745).",
    "kills": "ctest:pool_reentrancy_test",
    "old": """    ++size_;
    return_on_unwind claim{this, index};
    ::new (storage_[index].addr()) T(std::forward<Args>(args)...);
    claim.dismiss();
    generation_[index] = static_cast<generation_type>(generation_[index] + generation_type{1});  // odd: live
""",
    "new": """    generation_[index] = static_cast<generation_type>(generation_[index] + generation_type{1});  // odd: live
    ++size_;
    return_on_unwind claim{this, index};
    ::new (storage_[index].addr()) T(std::forward<Args>(args)...);
    claim.dismiss();
""",
}
