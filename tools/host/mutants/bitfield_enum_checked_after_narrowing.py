"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "bitfield_enum_checked_after_narrowing",
    "file": "include/metl/bitfield.hpp",
    "why": "encode_enum checks the value only after narrowing it to the storage "
           "type, so 257 in a std::uint8_t field compiles as 1 (#797).",
    "kills": "tool:clang++ -std=c++17 -fsyntax-only -Iinclude -Itests tests/bits/bitfield_test.cpp",
    "old": """        static_cast<underlying>(static_cast<T>(e)) != static_cast<underlying>(e)) {""",
    "new": """        false) {""",
}
