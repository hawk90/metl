"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "scheduler_nested_round_one_level",
    "file": "include/metl/coro/scheduler.hpp",
    "why": "a round nested two deep leaves out only the task of the round "
           "directly around it, and enters the outermost one while it runs (#743).",
    "kills": "ctest:coro_scheduler_reentrancy",
    "old": """    for (const round_frame* frame = round_; frame != nullptr; frame = frame->outer) {
      if (frame->polling == task) {
        return true;
      }
    }
    return false;""",
    "new": """    return round_->outer != nullptr && round_->outer->polling == task;""",
}
