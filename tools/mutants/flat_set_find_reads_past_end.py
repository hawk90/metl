"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_find_reads_past_end",
    "file": "include/metl/flat_set.hpp",
    "why": "flat_set::find of a key above every key compares the slot past size(), "
           "which holds a destroyed element after the largest key is erased; the result "
           "is still end(), so only the read of the dead key shows it (#770).",
    "kills": "ctest:flat_set_test",
    "old": """  METL_NODISCARD iterator find(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !comp_size_.functor()(key, data()[index])) {""",
    "new": """  METL_NODISCARD iterator find(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (!comp_size_.functor()(key, data()[index])) {""",
}
