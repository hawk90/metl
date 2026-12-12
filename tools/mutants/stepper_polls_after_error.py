"""A mutant for tools/check_mutants.py: one behaviour change a named gate must reject."""

# coro::stepper (#780)
MUTANT = {
    "name": "stepper_polls_after_error",
    "file": "include/metl/coro/stepper.hpp",
    "why": "a task that finished with an error is stepped again on the next poll.",
    "kills": "ctest:metl_coro_stepper_test",
    "old": "    if (state_ != step_result::yield) {\n      return false;\n    }",
    "new": "    if (state_ == step_result::done) {\n      return false;\n    }",
}
