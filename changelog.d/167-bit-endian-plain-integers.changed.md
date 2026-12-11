- **Breaking:** the `metl/bit.hpp` functions (`popcount`, `countl_zero`, `bit_width`,
  ...) and `metl/endian.hpp`'s `byteswap`, `to_/from_little_endian` and
  `to_/from_big_endian` no longer take `bool`, `char`, `wchar_t`, `char16_t` or
  `char32_t` (#167), as `format`/`parse` already refuse them. `popcount(true)` and
  `byteswap(u'a')` compiled. Plain `char` is unsigned on ARM, so `popcount('a')`
  compiled there and not on x86. Cast to the integer type you mean, such as
  `std::uint16_t` for a UTF-16 code unit. `std::byteswap` still takes them. C++20's
  `char8_t` is still taken, as by `format`/`parse`.
