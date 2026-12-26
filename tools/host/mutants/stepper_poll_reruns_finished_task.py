"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "stepper_poll_reruns_finished_task",
    "file": "include/metl/coro/stepper.hpp",
    "why": "poll() keeps calling step() on a task that finished with done.",
    "kills": "ctest:coro_stepper_test",
    "old": "    if (state_ != step_result::yield) {",
    "new": "    if (state_ == step_result::error) {",
}
