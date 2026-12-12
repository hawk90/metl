- The four `expected<void, E>::transform` overloads are `constexpr`, as the other monadic
  operations already were, so they can run in a constant expression from C++20 (#754).
- `mmio_reg` / `mmio_ptr` bit operations on a floating-point or pointer register now fail with
  the same static_assert as a `bool` register, naming the problem, instead of a raw operator error
  deep inside the header. Signed integer registers keep working (#754).
- `fixed_vector`'s `operator<=>` is no longer marked `constexpr`: it could never be evaluated in a
  constant expression. Calls at run time are unchanged (#754).
- Doc comments that no longer matched the code are corrected: `flat_map` / `flat_set` copy, move
  and swap costs, `expected` triviality and literal-type rules, `fixed_function` over-aligned or
  throwing-move callables and copy assignment, `versioned_handle` tags, `ring_buffer`
  `push_overwrite`, `fixed_vector` invalidation, `optional::emplace`, `fixed_priority_queue`
  clear-on-throw and the `irq_lock` core scope (#754).
