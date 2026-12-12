- `flat_map` and `static_unordered_map`: `try_emplace`, `emplace`, `insert_or_assign` and `try_insert_or_assign`
  direct-initialize the mapped value of a new element, as their `std::is_constructible`
  constraint and `std::map` say (#750). They built it with braces, so a narrowing value
  (`flat_map<int, std::uint8_t, 4>::try_emplace(1, 5)`) failed to compile on clang and warned on
  GCC, and a mapped type with an `explicit` constructor passed the constraint and then failed
  inside the header. A narrowing value now draws a consumer's `-Wconversion`, as a narrowing key
  already did.
