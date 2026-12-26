"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "bit_ceil_overflow_shifts_by_width",
    "file": "include/metl/bit.hpp",
    "why": "past the largest power of two, bit_ceil shifts by the type's width instead of returning 0 (#770).",
    "kills": "ctest:bit_test",
    "old": '  if (width >= detail::bit_width_v<T>) {\n    return 0;',
    "new": '  if (width > detail::bit_width_v<T>) {\n    return 0;',
}
