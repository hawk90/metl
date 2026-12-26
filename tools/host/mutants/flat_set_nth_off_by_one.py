"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "flat_set_nth_off_by_one",
    "file": "include/metl/flat_set.hpp",
    "why": "positional access returns the NEXT element.",
    "kills": "ctest:replay_fuzz_flat_set",
    "old": """  METL_NODISCARD const_reference nth(size_type index) const noexcept {
    METL_ASSERT(index < table_.comp_size.value);
    return data()[index];
  }""",
    "new": """  METL_NODISCARD const_reference nth(size_type index) const noexcept {
    METL_ASSERT(index < table_.comp_size.value);
    return data()[index + 1 < table_.comp_size.value ? index + 1 : index];
  }""",
}
