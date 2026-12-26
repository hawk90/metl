"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "intrusive_ptr_greater_on_equal",
    "file": "include/metl/intrusive_ptr.hpp",
    "why": 'intrusive_ptr > intrusive_ptr is true for equal pointers (#770).',
    "kills": "ctest:intrusive_ptr_test",
    "old": 'METL_NODISCARD inline bool operator>(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {\n  return rhs < lhs;',
    "new": 'METL_NODISCARD inline bool operator>(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {\n  return rhs <= lhs;',
}
