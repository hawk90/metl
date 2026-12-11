- `arena_allocator::try_emplace`, `object_pool::try_emplace` and `handle_pool::try_emplace`: a
  constructor that resets or rewinds the arena, or clears the pool, no longer frees the object
  being built (#745). The arena handed its storage to the next allocation while it was live and
  never ran its destructor; the pools ran `~T()` on the half-built object and returned a pointer
  or handle to a free slot. A reset or rewind from the constructor now stops at the object being
  built, as one from a destructor does (#572), and `clear()` passes over it and ends every other
  object. While its constructor runs, an `object_pool` object is not yet `contains`-ed.
