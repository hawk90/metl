"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "scheduler_nested_round_reenters",
    "file": "include/metl/coro/scheduler.hpp",
    "why": "a round run from inside a poll polls the task whose poll is still "
           "running, entering it while it runs (#743).",
    "kills": "ctest:coro_scheduler_reentrancy",
    "old": """    if (frame.outer != nullptr && polled_outside(e.slot.task)) {
      continue;
    }
""",
    "new": "",
}
