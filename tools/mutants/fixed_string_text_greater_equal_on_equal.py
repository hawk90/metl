"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# metl::fixed_string, text on the left (#776)
MUTANT = {
    "name": "fixed_string_text_greater_equal_on_equal",
    "file": "include/metl/fixed_string.hpp",
    "why": "\"abc\" >= s is false when s holds \"abc\".",
    "kills": "ctest:fixed_string_test",
    "old": """  friend bool operator>=(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) <= 0;""",
    "new": """  friend bool operator>=(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) < 0;""",
}
