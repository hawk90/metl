#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>

#include <metl/endian.hpp>

namespace {

// bool and the character types are refused (#167), as std::byteswap does not.
template <typename T, typename = void>
struct byteswap_accepts : std::false_type {};
template <typename T>
struct byteswap_accepts<T, std::void_t<decltype(metl::byteswap(std::declval<T>()))>> : std::true_type {};
static_assert(byteswap_accepts<unsigned char>::value && byteswap_accepts<std::int32_t>::value &&
                  byteswap_accepts<std::uint64_t>::value,
              "byteswap takes every integer type");
static_assert(!byteswap_accepts<bool>::value && !byteswap_accepts<char16_t>::value &&
                  !byteswap_accepts<char32_t>::value && !byteswap_accepts<char>::value,
              "byteswap refuses bool and the character types");

// A negative value swaps by its bytes; the sign is not carried along.
static_assert(metl::byteswap(std::int8_t{-2}) == -2, "one byte: unchanged");
static_assert(metl::byteswap(std::int16_t{-2}) == -257, "0xFFFE -> 0xFEFF");
static_assert(metl::byteswap(std::int32_t{-2}) == -16777217, "0xFFFFFFFE -> 0xFEFFFFFF");
static_assert(metl::byteswap(std::int64_t{-2}) == -72057594037927937, "0xFF..FE -> 0xFEFF..FF");
static_assert(metl::byteswap(std::int16_t{0x0080}) == INT16_MIN, "a positive value can become negative");

constexpr bool static_checks() {
  if (metl::byteswap<std::uint16_t>(0x1234u) != 0x3412u) {
    return false;
  }

  if (metl::byteswap<std::uint32_t>(0x12345678u) != 0x78563412u) {
    return false;
  }

  if (metl::byteswap<std::uint8_t>(0xa5u) != 0xa5u) {
    return false;
  }

  if (metl::from_little_endian<std::uint32_t>(metl::to_little_endian<std::uint32_t>(0x11223344u)) !=
      0x11223344u) {
    return false;
  }

  return metl::from_big_endian<std::uint32_t>(metl::to_big_endian<std::uint32_t>(0x55667788u)) == 0x55667788u;
}

static_assert(static_checks(), "endian constexpr checks failed");

}  // namespace

int main() {
  if (metl::byteswap<std::uint64_t>(0x0102030405060708ull) != 0x0807060504030201ull) {
    return 1;
  }

  if (metl::from_little_endian<std::int32_t>(metl::to_little_endian<std::int32_t>(0x12345678)) !=
      0x12345678) {
    return 2;
  }

  if (metl::from_big_endian<std::int16_t>(metl::to_big_endian<std::int16_t>(0x1234)) != 0x1234) {
    return 3;
  }

  if constexpr (metl::endian::native == metl::endian::little) {
    if (metl::to_little_endian<std::uint32_t>(0x01020304u) != 0x01020304u) {
      return 4;
    }
    if (metl::to_big_endian<std::uint32_t>(0x01020304u) != 0x04030201u) {
      return 5;
    }
  } else {
    if (metl::to_big_endian<std::uint32_t>(0x01020304u) != 0x01020304u) {
      return 6;
    }
    if (metl::to_little_endian<std::uint32_t>(0x01020304u) != 0x04030201u) {
      return 7;
    }
  }

  // Byte-representation check — independent of the host's native endianness.
  // Exercises endian::native detection on real hardware: to_big_endian must lay
  // the most-significant byte first in memory, to_little_endian the least. This
  // is the check that a big-endian CI target (e.g. powerpc64) validates end to
  // end, and it fails loudly if endian::native were ever mis-detected.
  {
    const std::uint32_t be = metl::to_big_endian<std::uint32_t>(0x01020304u);
    unsigned char bytes[sizeof(be)];
    std::memcpy(bytes, &be, sizeof(be));
    if (bytes[0] != 0x01 || bytes[1] != 0x02 || bytes[2] != 0x03 || bytes[3] != 0x04) {
      return 8;
    }

    const std::uint32_t le = metl::to_little_endian<std::uint32_t>(0x01020304u);
    std::memcpy(bytes, &le, sizeof(le));
    if (bytes[0] != 0x04 || bytes[1] != 0x03 || bytes[2] != 0x02 || bytes[3] != 0x01) {
      return 9;
    }
  }

  // A one-byte swap at run time: the only other one is inside static_assert.
  volatile std::uint8_t one_byte = 0xa5u;
  if (metl::byteswap<std::uint8_t>(one_byte) != 0xa5u) {
    return 10;
  }

  return 0;
}
