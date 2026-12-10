- **Breaking:** `crc8`, `crc16` and `crc32` no longer take a `char*` or `const char*`
  (#167). The NUL scan read past an unterminated buffer. Give the length, through the
  new `constexpr` `crcN(const char* text, std::size_t length, params)` overload.
- **Fixed:** a `char[N]`, string literals included, is checksummed up to its first NUL
  and never past N. A terminated array gives the same result as before
  (`crc32("123456789")` is still `cbf43926`); an unterminated one used to read past
  its end.
- **Breaking:** `fnv1a_hash` no longer hashes a `char*` or `const char*` (#167), for
  the same reason. Hash a `span<const char>`, a `fixed_string` or a `char[N]`. A
  transparent lookup with a `char*` key no longer compiles.
