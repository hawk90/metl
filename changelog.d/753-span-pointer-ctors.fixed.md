- `span`'s iterator-pair constructor accepts an end pointer that is less qualified than the element
  type, as `std::span` does: `span<const int>(p, p + 3)` with an `int* p`, and
  `span<const int>(v.begin(), v.end())` on a `fixed_vector<int>` (#753). It required exactly `T*`.
- **Breaking (source):** the pointer-and-count and iterator-pair constructors refuse a pointer to
  a derived class, as `std::span` does (#761). `span<Base>(derived_ptr, 3)` compiled and indexed by
  `sizeof(Base)` through `Derived` elements, so `s[1]` read the middle of `derived_ptr[0]`. The
  array, container and span constructors already refused it. Other conversions to `T*` (`nullptr`,
  a class with `operator T*`) still reach the count form.
