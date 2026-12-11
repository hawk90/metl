#pragma once

/// @file
/// @brief Progress guarantees for the CRC-16 functions (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | one byte, table build (`METL_CRC_TABLE` on) | wait-free, bounded |
///   | one byte, bitwise (`METL_CRC_TABLE` off) | wait-free, 8 iterations |
///   | a buffer | wait-free, bounded by the length you pass |
///   | a `char[N]` | wait-free, bounded by N |
///
/// Per-byte cost is a compile-time constant either way -- two nibble-table lookups, or a
/// fixed eight shift-and-conditional-xor steps. Whole-buffer cost is that constant
/// times the length, and the length is the caller's, so a caller with a deadline
/// bounds it by choosing how much to feed in at a time.
///
/// A `char[N]`, string literals included, is checksummed up to its first NUL and
/// never past N. A `char*` has no such bound, so it is refused: give the
/// length, as `crc16(text, length)`.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/crc.hpp"
#include "metl/span.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Tunable parameters for the CRC-16 computation.
///
/// To checksum a message in parts, seed each later part from the previous result
/// with `initial = previous ^ final_xor`, and keep `final_xor` the same:
/// @code
/// const auto first = metl::crc16(part_one, params);
/// const std::uint16_t seed = first ^ params.final_xor;
/// const auto whole = metl::crc16(part_two, {seed, params.final_xor});
/// @endcode
/// `whole` equals one call over both parts.
struct crc16_params {
  std::uint16_t initial = 0xFFFFu;    ///< Initial CRC register value (default CRC-16/CCITT-FALSE seed).
  std::uint16_t final_xor = 0x0000u;  ///< Value XORed into the CRC before it is returned.
};

namespace detail {

constexpr std::uint16_t crc16_polynomial = 0x1021u;

constexpr std::uint16_t crc16_update_byte(std::uint16_t crc, std::uint8_t byte) noexcept {
#if METL_CRC_TABLE
  return crc_update_byte_forward<std::uint16_t, crc16_polynomial>(crc, byte);
#else
  crc ^= static_cast<std::uint16_t>(byte) << 8u;
  for (int bit = 0; bit < 8; ++bit) {
    crc = (crc & 0x8000u) != 0u ? static_cast<std::uint16_t>((crc << 1u) ^ crc16_polynomial)
                                : static_cast<std::uint16_t>(crc << 1u);
  }
  return crc;
#endif
}

}  // namespace detail

/// @brief Computes a 16-bit CRC over a byte span (polynomial 0x1021, MSB-first, no reflection).
/// @param bytes The bytes to checksum.
/// @param params Initial and final-XOR values (default: initial 0xFFFF, final 0x0000).
/// @return The CRC-16 checksum. constexpr and heap-free.
/// @note Uses a 16-entry nibble table by default (32 bytes of flash for this width).
///       Set `METL_CRC_TABLE=0` for the table-free version; results are identical.
METL_NODISCARD constexpr std::uint16_t crc16(span<const std::uint8_t> bytes,
                                             crc16_params params = {}) noexcept {
  return detail::crc_fold(bytes, params.initial, params.final_xor, detail::crc16_update_byte);
}

/// @brief Computes a 16-bit CRC over a raw memory buffer.
/// @param data Pointer to the first byte.
/// @param size Number of bytes to checksum.
/// @param params Initial and final-XOR values (default: initial 0xFFFF, final 0x0000).
/// @return The CRC-16 checksum. Heap-free. Not constexpr: a `const void*` cannot be cast
///         to bytes in a constant expression. For a compile-time CRC, pass a
///         `span<const std::uint8_t>`.
METL_NODISCARD inline std::uint16_t crc16(const void* data,
                                          std::size_t size,
                                          crc16_params params = {}) noexcept {
  return crc16(span<const std::uint8_t>(static_cast<const std::uint8_t*>(data), size), params);
}

/// @brief Computes a 16-bit CRC over `length` characters.
/// @param text Pointer to the first character; a NUL is a character like any other.
/// @param length Number of characters to checksum.
/// @param params Initial and final-XOR values.
/// @return The CRC-16 checksum. constexpr and heap-free: `crc16("123456789", 9)`.
// A template on the character type, so `crc16(nullptr, 0)` deduces nothing here
// and still means the `const void*` overload.
template <typename C, std::enable_if_t<std::is_same_v<C, char>, int> = 0>
METL_NODISCARD constexpr std::uint16_t crc16(const C* text,
                                             std::size_t length,
                                             crc16_params params = {}) noexcept {
  return detail::crc_fold(text, length, params.initial, params.final_xor, detail::crc16_update_byte);
}

/// @brief Computes a 16-bit CRC over a `char` array's characters before its first
///        NUL, never past its end: a literal's terminator is excluded.
/// @param text The array.
/// @param params Initial and final-XOR values.
/// @return The CRC-16 checksum. constexpr and heap-free.
/// @warning This is text, not a buffer: a `char` array with a NUL inside is
///          checksummed only up to that NUL, so `crc16(frame)` and
///          `crc16(frame, sizeof frame)` differ. Checksum binary data as a
///          `span<const std::uint8_t>`, or give the length.
/// @note A `char*` or `const char*` is refused: it has no bound. Give the
///       length, as `crc16(text, length)`.
template <typename S,
          std::enable_if_t<detail::is_crc_char_array_v<S> || detail::is_crc_char_pointer_v<S>, int> = 0>
METL_NODISCARD constexpr std::uint16_t crc16(const S& text, crc16_params params = {}) noexcept {
  if constexpr (detail::is_crc_char_pointer_v<S>) {
    static_assert(detail::crc_text_refused_v<S>, METL_DETAIL_CRC_TEXT_MESSAGE);
    return 0;
  } else {
    return detail::crc_fold(text,
                            detail::bounded_c_string_length(text),
                            params.initial,
                            params.final_xor,
                            detail::crc16_update_byte);
  }
}

METL_DETAIL_ABI_END
}  // namespace metl
