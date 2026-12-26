"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "intrusive_ptr_nullptr_ge_on_null",
    "file": "include/metl/intrusive_ptr.hpp",
    "why": 'nullptr >= a null intrusive_ptr is false (#770).',
    "kills": "ctest:intrusive_ptr_test",
    "old": 'METL_NODISCARD inline bool operator>=(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {\n  return !(nullptr < rhs);',
    "new": 'METL_NODISCARD inline bool operator>=(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {\n  return !(nullptr <= rhs);',
}
