"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_pinned_emplace_throw_not_stopped",
    "file": "include/metl/expected.hpp",
    "why": "a same-state emplace of a non-movable member whose constructor "
           "throws leaves the expected holding the destroyed old member (#748).",
    "kills": "ctest:expected_regression",
    "old": """    try {
      ::new (static_cast<void*>(slot)) U(std::forward<Args>(args)...);
    } catch (...) {
      undo_failed();
    }""",
    "new": """    ::new (static_cast<void*>(slot)) U(std::forward<Args>(args)...);""",
}
