- **Breaking:** `flat_map::value_type` and `static_unordered_map::value_type` hold a
  `const Key`, as `std::map`'s does. `it->key = k` compiled and broke the order or
  the bucket, so a later `find` missed the element (#722); it no longer compiles.
  `it->value = v`, structured bindings and `erase_if` predicates that take
  `value_type&` or `auto&` still work, but cannot write the key. `value_type` is no
  longer assignable, so code that copies elements out and assigns them back
  (`std::sort`, `std::swap` on elements) fails to compile.
- **Breaking:** the key type must be copy constructible. A move-only key, such as
  `std::unique_ptr`, compiled before and is now rejected by a `static_assert`:
  relocating an element copies its const key.
- **Changed:** elements are relocated by construct-then-destroy, so `flat_map`'s
  insert and erase, both maps' `swap` and move operations, and the unordered
  tombstone rebuild copy the key (`const Key&&` binds to the copy constructor).
  `std::move(it->key)` copies too, and leaves the element findable; before, it
  emptied the key in place and a later `find` missed it. For a trivially copyable
  key, such as an integer or `metl::fixed_string`, nothing else changes but the
  speed of `flat_map`'s insert shift: per element, 6 instructions instead of 10 on
  Cortex-M3, M4 and M7, and 12 instead of 11 on Cortex-M0 (ARM GCC 14, `-Os`,
  `u32` keys and values). For a key whose copy can throw, such as `std::string`:
  - the maps' move constructor, move assignment and `swap`, and `flat_map::erase`,
    are no longer `noexcept`, so `std::vector` of such maps copies them when it
    grows;
  - `flat_map` insert and erase can throw part-way through the shift, and then
    empty the map, as `std::flat_map` does;
  - `static_unordered_map` never reclaims its tombstones, so misses get slower
    under erase/insert churn (lookups stay bounded by the bucket count).
- **Changed:** `swap` no longer calls the elements' own `swap`; it relocates both
  elements through a temporary. The free `swap` overloads are declared when the
  mapped type is move constructible and the comparator (hasher, key comparison)
  is swappable, which is what member `swap` needs.
