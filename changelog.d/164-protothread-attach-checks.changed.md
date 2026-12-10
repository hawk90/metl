- `coro::scheduler::attach_protothread` and `try_attach_protothread` require a class derived from
  `coro::protothread` whose `run()` is `noexcept` (#164). A look-alike class with a `bool run()`, or a
  `run()` that may throw, no longer compiles. `run()` still returns true when done.
