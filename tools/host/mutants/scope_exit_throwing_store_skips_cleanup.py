"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "scope_exit_throwing_store_skips_cleanup",
    "file": "include/metl/scope_exit.hpp",
    "why": "when storing the callable throws, the cleanup it was meant to "
           "guarantee never runs.",
    "kills": "ctest:conditional_noexcept",
    "old": """    if constexpr (!nothrow_store<G>) {
      static_cast<void>(func());  // a callable's result is dropped, [[nodiscard]] or not
    }""",
    "new": """    if constexpr (!nothrow_store<G>) {
    }""",
}
