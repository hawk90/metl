"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "bitfield_constant_wide_value_masked",
    "file": "include/metl/bitfield.hpp",
    "why": "insert stops refusing a too-wide value in a constant expression, so "
           "constexpr bitfield<4, 3>::insert(0, 9) compiles and writes field value 1 again.",
    "kills": "tool:clang++ -std=c++17 -fsyntax-only -Iinclude -Itests tests/bits/bitfield_test.cpp",
    "old": """  METL_NODISCARD static constexpr T insert(T value, T field_val) noexcept {
    if (detail::in_constant_evaluation() && !fits(field_val)) {""",
    "new": """  METL_NODISCARD static constexpr T insert(T value, T field_val) noexcept {
    if (false) {""",
}
