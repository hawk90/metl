#pragma once

/// @file
/// @brief Progress guarantees for the CRC-32 functions (docs/SCOPE.md section 1).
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
/// length, as `crc32(text, length)`.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/crc.hpp"
#include "metl/span.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Tunable parameters for the CRC-32 computation.
///
/// To checksum a message in parts, seed each later part from the previous result
/// with `initial = previous ^ final_xor`, and keep `final_xor` the same:
/// @code
/// const auto first = metl::crc32(part_one, params);
/// const std::uint32_t seed = first ^ params.final_xor;
/// const auto whole = metl::crc32(part_two, {seed, params.final_xor});
/// @endcode
/// `whole` equals one call over both parts.
struct crc32_params {
  std::uint32_t initial = 0xFFFFFFFFu;    ///< Initial CRC register value (default ISO-HDLC/zlib seed).
  std::uint32_t final_xor = 0xFFFFFFFFu;  ///< Value XORed into the CRC before it is returned.
};

namespace detail {

constexpr std::uint32_t crc32_polynomial = 0xEDB88320u;

constexpr std::uint32_t crc32_update_byte(std::uint32_t crc, std::uint8_t byte) noexcept {
#if METL_CRC_TABLE
  return crc_update_byte_reflected<std::uint32_t, crc32_polynomial>(crc, byte);
#else
  crc ^= byte;
  for (int bit = 0; bit < 8; ++bit) {
    crc = (crc & 1u) != 0u ? (crc >> 1u) ^ crc32_polynomial : (crc >> 1u);
  }
  return crc;
#endif
}

}  // namespace detail

/// @brief Computes a 32-bit CRC over a byte span (reflected polynomial 0xEDB88320, LSB-first).
/// @param bytes The bytes to checksum.
/// @param params Initial and final-XOR values (default: both 0xFFFFFFFF, i.e. standard CRC-32/zlib).
/// @return The CRC-32 checksum. constexpr and heap-free.
/// @note Uses a 16-entry nibble table by default (64 bytes of flash for this width),
///       which measured ~1.7x faster than the bit-at-a-time path on an arm64 host.
///       Set `METL_CRC_TABLE=0` for the table-free version; results are identical.
METL_NODISCARD constexpr std::uint32_t crc32(span<const std::uint8_t> bytes,
                                             crc32_params params = {}) noexcept {
  return detail::crc_fold(bytes, params.initial, params.final_xor, detail::crc32_update_byte);
}

/// @brief Computes a 32-bit CRC over a raw memory buffer.
/// @param data Pointer to the first byte.
/// @param size Number of bytes to checksum.
/// @param params Initial and final-XOR values (default: both 0xFFFFFFFF).
/// @return The CRC-32 checksum. Heap-free. Not constexpr: a `const void*` cannot be cast
///         to bytes in a constant expression. For a compile-time CRC, pass a
///         `span<const std::uint8_t>`.
METL_NODISCARD inline std::uint32_t crc32(const void* data,
                                          std::size_t size,
                                          crc32_params params = {}) noexcept {
  return crc32(span<const std::uint8_t>(static_cast<const std::uint8_t*>(data), size), params);
}

/// @brief Computes a 32-bit CRC over `length` characters.
/// @param text Pointer to the first character; a NUL is a character like any other.
/// @param length Number of characters to checksum.
/// @param params Initial and final-XOR values.
/// @return The CRC-32 checksum. constexpr and heap-free: `crc32("123456789", 9)`.
// A template on the character type, so `crc32(nullptr, 0)` deduces nothing here
// and still means the `const void*` overload.
template <typename C, std::enable_if_t<std::is_same_v<C, char>, int> = 0>
METL_NODISCARD constexpr std::uint32_t crc32(const C* text,
                                             std::size_t length,
                                             crc32_params params = {}) noexcept {
  return detail::crc_fold(text, length, params.initial, params.final_xor, detail::crc32_update_byte);
}

/// @brief Computes a 32-bit CRC over a `char` array's characters before its first
///        NUL, never past its end: a literal's terminator is excluded.
/// @param text The array.
/// @param params Initial and final-XOR values.
/// @return The CRC-32 checksum. constexpr and heap-free.
/// @warning This is text, not a buffer: a `char` array with a NUL inside is
///          checksummed only up to that NUL, so `crc32(frame)` and
///          `crc32(frame, sizeof frame)` differ. Checksum binary data as a
///          `span<const std::uint8_t>`, or give the length.
/// @note A `char*` or `const char*` is refused: it has no bound. Give the
///       length, as `crc32(text, length)`.
template <typename S,
          std::enable_if_t<detail::is_crc_char_array_v<S> || detail::is_crc_char_pointer_v<S>, int> = 0>
METL_NODISCARD constexpr std::uint32_t crc32(const S& text, crc32_params params = {}) noexcept {
  if constexpr (detail::is_crc_char_pointer_v<S>) {
    static_assert(detail::crc_text_refused_v<S>, METL_DETAIL_CRC_TEXT_MESSAGE);
    return 0;
  } else {
    return detail::crc_fold(text,
                            detail::bounded_c_string_length(text),
                            params.initial,
                            params.final_xor,
                            detail::crc32_update_byte);
  }
}

METL_DETAIL_ABI_END
}  // namespace metl
