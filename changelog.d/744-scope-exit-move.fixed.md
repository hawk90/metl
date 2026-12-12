- `scope_exit`'s move constructor follows P0052, as its converting constructor already did (#744):
  it moves the callable only when that cannot throw, and copies it otherwise, so a throw leaves the
  source armed with its callable intact. It used to move regardless, and a throwing move left the
  source armed with a moved-from callable, which its destructor then ran. The move constructor is
  `noexcept` when the callable's move or copy is.
- **Breaking (source):** a `scope_exit` over a callable that can only be moved, by a move that can
  throw, has no move constructor, as in P0052: nothing could be built from it safely. A guard
  built in place (`auto g = make_scope_exit(...)`) is not moved and is unaffected.
