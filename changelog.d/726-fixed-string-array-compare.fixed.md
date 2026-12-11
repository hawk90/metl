- `fixed_string` compared with a `char[N]` or `const char[N]` reads it up to its first NUL and never
  past N, as `fnv1a_hash` already hashed it (#726). A heterogeneous lookup with an unterminated
  fixed-width field key (`static_unordered_map<fixed_string<7>, V, N, fnv1a_hash, std::equal_to<>>`,
  `flat_map<..., std::less<>>`) read one past the array and could miss the key. A terminated array
  and a string literal compare as before.
- **Breaking (source):** the comparisons with C text now take exactly a `const char*`, a `char*` or
  a `char` array. A class that only converts to `const char*` no longer compares with a
  `fixed_string`; convert it explicitly. Comparing with `nullptr` or `0` no longer compiles; it
  tripped `METL_HARDEN` at run time before.
