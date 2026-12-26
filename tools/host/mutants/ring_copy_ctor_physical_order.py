"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "ring_copy_ctor_physical_order",
    "file": "include/metl/detail/ring_core.hpp",
    "why": "copy construction walks the storage from slot 0, so a wrapped ring comes out rotated (#755).",
    "kills": "ctest:ring_buffer_test",
    "old": """  ring_core(detail::gated_param<std::is_copy_constructible_v<T>, const ring_core&, 0> other) : ring_core() {
    METL_DETAIL_READS(seen, other)
    for (size_type i = 0; i < other.size_; ++i) {
      (void)emplace_back(other.at(i));""",
    "new": """  ring_core(detail::gated_param<std::is_copy_constructible_v<T>, const ring_core&, 0> other) : ring_core() {
    METL_DETAIL_READS(seen, other)
    for (size_type i = 0; i < other.size_; ++i) {
      (void)emplace_back(other.storage_at(i));""",
}
