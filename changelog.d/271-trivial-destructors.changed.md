- A container whose elements have trivial destructors now has one too, so an
  object at namespace scope no longer registers a destructor through
  `__cxa_atexit`. That covers `fixed_vector`, `fixed_stack`,
  `fixed_priority_queue`, `fixed_deque`, `fixed_queue`, `ring_buffer`, the flat
  and unordered maps and sets, `spsc_queue` and `mpmc_queue`. Three such globals
  in one Cortex-M3 image took 296 B less flash with ARM GCC 14.2. Copying and
  passing a container work as before (#271).
- `flat_map<Key, T, 0>` is now the size of its `size()` alone, as `flat_set` is:
  8 B instead of 16 B on a 64-bit host (#271).
