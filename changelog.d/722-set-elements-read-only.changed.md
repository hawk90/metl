- **Breaking:** `flat_set` and `static_unordered_set` elements are read-only, as in
  `std::set`: `iterator` is now `const_iterator`, `nth()` returns `const Key&`, and
  `erase_if` hands its predicate a `const Key&`. Writing an element through an
  iterator (`*s.begin() = k`) compiled and broke the order or the bucket, so a later
  `find` missed it (#722). Such code no longer compiles: erase the element and
  insert the new key instead. A predicate that takes `Key&` must take `const Key&`
  or `auto&`.
