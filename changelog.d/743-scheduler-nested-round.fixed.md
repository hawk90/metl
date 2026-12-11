- A `coro::scheduler` round run from inside a task's poll (`run_once` called from a poll) leaves out
  every task whose poll is still running: the task that called it, and any task an outer round is
  polling (#743). It polled them again, entering a protothread's `run()` while its continuation
  was mid-update. A task that detached and attached itself before running the round is left out
  too. The nested round does not count those tasks in its result; the outer round polls them as
  usual. `deadline_scheduler` already never entered a task twice.
