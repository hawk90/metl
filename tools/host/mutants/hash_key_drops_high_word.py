"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "hash_key_drops_high_word",
    "file": "include/metl/detail/bucket_hash.hpp",
    "why": "a key wider than size_t hashed by std::hash loses its high word again "
           "(libstdc++ casts), so keys that differ only there collide and lookups "
           "scan the table.",
    "kills": "tool:clang++ -std=gnu++17 -fsyntax-only -Iinclude -Itests tests/containers/unordered_wide_key_test.cpp",
    "old": """  if constexpr (std::is_same_v<Hash, std::hash<K>> && (std::is_integral_v<K> || std::is_enum_v<K>) &&
                (sizeof(K) > sizeof(std::size_t))) {""",
    "new": """  if constexpr (false) {""",
}
