- `coro::scheduler::detach` and `is_attached` take the task by reference (#164) and look it up where
  `attach_stepper` / `attach_protothread` stored it. `detach(&task)` returned false, and left the task
  attached, for `struct T : other, stepper`. The pointer forms are renamed `detach_raw(void*)` and
  `is_attached_raw(void*)`. Breaking, loudly: `detach(&task)` and `detach(pointer)` no longer compile.
