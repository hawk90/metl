- **Breaking (source):** `new T[n]` and `delete[] p` on a `coro::stepper` or a type derived from it
  no longer compile, as the scalar `new T` and `delete p` already did not (#742). They went
  through the global `operator new[]` and `operator delete[]`, so a stepper could be put on the
  heap after all, and the image linked the heap the header says it keeps out. Placement
  `::new (p) T[n]` still works.
