- **Breaking:** `crc8`, `crc16` and `crc32` no longer take a `char*` or `const char*`
  (#167). The NUL scan read past an unterminated buffer. Give the length, through the
  new `constexpr` `crcN(const char* text, std::size_t length, params)` overload.
  `crcN(nullptr, 0)` still means the `const void*` overload.
- **Fixed:** a `char[N]`, string literals included, is checksummed up to its first NUL
  and never past N. A terminated array gives the same result as before
  (`crc32("123456789")` is still `cbf43926`); an unterminated one used to read past
  its end. This is text, not a buffer: a `char` array with a NUL inside stops there,
  so `crc32(frame)` and `crc32(frame, sizeof frame)` differ. Checksum binary data as a
  `span<const std::uint8_t>`. A `volatile char` array is not taken, as before.
- **Breaking:** `fnv1a_hash` no longer hashes a `char*` or `const char*` (#167), for
  the same reason. Hash a `span<const char>`, a `fixed_string` or a `char[N]`. A
  transparent lookup with a `char*` key no longer compiles.
