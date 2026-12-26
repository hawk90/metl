"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

# metl::expected without exceptions (#770); the host build has them on.
MUTANT = {
    "name": "expected_replace_live_skips_without_exceptions",
    "file": "include/metl/expected.hpp",
    "why": "without exceptions, emplace into a value whose move may throw takes no branch at all, so the old value stays.",
    "kills": "qemu:cortex-m3:vocab/expected_test.cpp",
    "old": "} else if constexpr (std::is_nothrow_move_constructible_v<U> || METL_NO_EXCEPTIONS) {",
    "new": "} else if constexpr (std::is_nothrow_move_constructible_v<U>) {",
}
