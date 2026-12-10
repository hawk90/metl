- **Breaking (source):** `metl::monotonic_buffer` (including `monotonic_buffer<0>`) is no longer
  copyable or movable (#165), as `arena_allocator` and the pools already are. A copy duplicated the
  bytes, but every pointer already handed out still pointed into the source, so a `reset()` of one
  buffer left the other's objects untracked. Copying, assigning, or returning a named buffer now fails
  to compile; returning a temporary (`return monotonic_buffer<64>{};`) still compiles, since
  C++17 makes no copy or move there. Keep one buffer and pass it by reference.
