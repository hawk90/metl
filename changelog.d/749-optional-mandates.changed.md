- **Breaking (source):** `optional<T>` rejects `T` = `in_place_t` or `nullopt_t` (any cv), and
  `optional::or_else` requires its callable to return the same `optional` type, as `std::optional`
  mandates (#749). Both used to compile and give the wrong engagement: `transform` with a function
  returning `nullopt` gave an EMPTY `optional<nullopt_t>` although the source was engaged and the
  function ran, and on an empty `optional<optional<int>>` an `or_else` returning an empty
  `optional<int>` gave an ENGAGED outer optional. A fallback of another optional type, such as an
  `optional<int>` for an `optional<long>`, no longer compiles either; return `optional<long>` from
  it. Each of these now fails to compile; none changes meaning silently.
