"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "hash_key_enum_drops_high_word",
    "file": "include/metl/detail/bucket_hash.hpp",
    "why": "an enum key wider than size_t hashed by std::hash loses its high word (#838).",
    "kills": "tool:clang++ -std=gnu++17 -fsyntax-only -Iinclude -Itests tests/containers/unordered_wide_key_test.cpp",
    "old": """(std::is_integral_v<K> || std::is_enum_v<K>)""",
    "new": """std::is_integral_v<K>""",
}
