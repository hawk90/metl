"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "intrusive_ptr_raw_greater_on_equal",
    "file": "include/metl/intrusive_ptr.hpp",
    "why": 'intrusive_ptr > raw pointer is true for the same address (#770).',
    "kills": "ctest:intrusive_ptr_test",
    "old": 'METL_NODISCARD inline bool operator>(const intrusive_ptr<T>& lhs, T* rhs) noexcept {\n  return rhs < lhs;',
    "new": 'METL_NODISCARD inline bool operator>(const intrusive_ptr<T>& lhs, T* rhs) noexcept {\n  return rhs <= lhs;',
}
