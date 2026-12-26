"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "ring_move_ctor_physical_order",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "move construction walks the storage from slot 0, so a wrapped ring comes out rotated (#755).",
    "kills": "ctest:ring_buffer_test",
    "old": """      : ring_core() {
    {
      METL_DETAIL_RUNS(code, other, any)
      for (size_type i = 0; i < other.size_; ++i) {
        (void)emplace_back(static_cast<T&&>(other.at(i)));""",
    "new": """      : ring_core() {
    {
      METL_DETAIL_RUNS(code, other, any)
      for (size_type i = 0; i < other.size_; ++i) {
        (void)emplace_back(static_cast<T&&>(other.storage_at(i)));""",
}
