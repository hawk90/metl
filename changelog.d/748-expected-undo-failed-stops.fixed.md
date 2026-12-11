- An `expected` switch that throws and cannot be undone stops at `METL_HARDEN` instead of throwing
  on with a destroyed member (#748). That is when the move that puts the old member back throws
  too (both `T` and `E` with a move that can throw, or a same-state `emplace` whose type's move
  throws twice), or when a non-movable member's constructor throws in a same-state `emplace`. The
  exception used to leave the expected holding neither member: its destructor stopped later at
  `METL_HARDEN`, or, with trivially destructible members, nothing stopped and `error()` with
  `METL_ASSERT` stripped read a destroyed object. A single throw is still undone as before.
  `std::expected` rejects these types at compile time instead; METL keeps accepting them, so
  `-fno-exceptions` builds, where none of this can happen, keep assignment and `emplace`.
