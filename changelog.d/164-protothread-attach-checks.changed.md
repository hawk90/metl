- `coro::scheduler::attach_protothread` and `try_attach_protothread` require a `noexcept` `run()` (#164).
  A `run()` that may throw no longer compiles. `run()` still returns true when done, and a class with a
  `bool run()` that does not derive from `coro::protothread` still attaches.
