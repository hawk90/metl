"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "expected_undo_failed_not_stopped",
    "file": "include/metl/expected.hpp",
    "why": "when the move that undoes a failed switch throws too, the exception "
           "leaves the expected holding a destroyed member (#748).",
    "kills": "ctest:expected_regression",
    "old": """void restore_backup(U* slot, U& backup) noexcept {
  try {
    ::new (static_cast<void*>(slot)) U(static_cast<U&&>(backup));
  } catch (...) {
    undo_failed();
  }
}""",
    "new": """void restore_backup(U* slot, U& backup) {
  ::new (static_cast<void*>(slot)) U(static_cast<U&&>(backup));
}""",
}
