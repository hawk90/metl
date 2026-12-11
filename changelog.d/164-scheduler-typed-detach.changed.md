- `coro::scheduler::detach` and `is_attached` take the task by reference (#164). `detach(&task)` returned
  false, and left the task attached, for `struct T : other, stepper`. A task attached with
  `attach_stepper` or `attach_protothread` is now found by the object itself or by its `stepper` or
  `protothread` base; `attach_protothread` stores the `protothread` subobject, as `attach_stepper`
  stores the `stepper` one. The pointer forms are renamed `detach_raw(void*)` and
  `is_attached_raw(void*)`. Breaking, loudly: `detach(&task)` and `detach(pointer)` no longer compile.
  Not caught by the compiler: a task attached with `attach(&task, fn)` must be detached with
  `detach_raw(&task)`; `detach(task)` looks at the `stepper` or `protothread` subobject and returns false
  when that base is not the first one. A class derived from both `stepper` and `protothread` no longer
  compiles as a task.
