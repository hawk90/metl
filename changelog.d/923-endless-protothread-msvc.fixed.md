- MSVC no longer warns about unreachable code (C4702) in a protothread that loops
  with `for (;;)` and never ends. Other compilers get the same code as before (#923).
