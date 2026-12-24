#pragma once

/// @file
/// @brief Shared CRC machinery for the CRC-8/16/32 headers: nibble tables,
///        per-byte update steps and the span / character fold adapters.
///
/// The three public CRC widths (crc8/crc16/crc32) differ only in polynomial,
/// shift direction and register width. This file holds everything they share,
/// parameterized on those: the compile-time nibble lookup table
/// (`crc_nibble_table`), the reflected and forward per-byte update steps built
/// on it, the bounded NUL scan of a `char[N]`, and the adapters that fold a byte
/// span or `length` characters through an update step. A width header supplies only
/// its parameters.

#include "metl/config.hpp"
#include "metl/span.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @brief Nibble lookup table for a CRC register, built at compile time.
///
/// Four bits per step instead of one, so a byte costs two table lookups instead
/// of eight shift-and-conditional-xor iterations. Sixteen entries, so the flash
/// cost is `16 * sizeof(Crc)`: 16 bytes for CRC-8, 32 for CRC-16, 64 for CRC-32.
///
/// A 256-entry byte table would be roughly twice as fast again, but it costs
/// 1 KiB for CRC-32 alone — a poor trade on the parts this library targets, and
/// deliberately not offered until someone has the use case.
///
/// @tparam Crc Register type.
/// @tparam Polynomial Generator polynomial in the register's own bit order.
/// @tparam Reflected True for LSB-first (reflected) CRCs such as CRC-32,
///         false for MSB-first ones such as CRC-8 and CRC-16.
template <typename Crc, Crc Polynomial, bool Reflected>
struct crc_nibble_table {
  Crc entries[16];
};

/// Builds the reflected (LSB-first) nibble table.
template <typename Crc, Crc Polynomial>
constexpr crc_nibble_table<Crc, Polynomial, true> make_crc_nibble_table_reflected() noexcept {
  crc_nibble_table<Crc, Polynomial, true> table{};
  for (unsigned index = 0; index < 16u; ++index) {
    Crc value = static_cast<Crc>(index);
    for (int step = 0; step < 4; ++step) {
      value = ((value & Crc{1}) != Crc{0}) ? static_cast<Crc>((value >> 1u) ^ Polynomial)
                                           : static_cast<Crc>(value >> 1u);
    }
    table.entries[index] = value;
  }
  return table;
}

/// Builds the forward (MSB-first) nibble table.
template <typename Crc, Crc Polynomial>
constexpr crc_nibble_table<Crc, Polynomial, false> make_crc_nibble_table_forward() noexcept {
  constexpr unsigned width = sizeof(Crc) * 8u;
  constexpr Crc top_bit = static_cast<Crc>(Crc{1} << (width - 1u));

  crc_nibble_table<Crc, Polynomial, false> table{};
  for (unsigned index = 0; index < 16u; ++index) {
    Crc value = static_cast<Crc>(static_cast<Crc>(index) << (width - 4u));
    for (int step = 0; step < 4; ++step) {
      value = ((value & top_bit) != Crc{0}) ? static_cast<Crc>((value << 1u) ^ Polynomial)
                                            : static_cast<Crc>(value << 1u);
    }
    table.entries[index] = value;
  }
  return table;
}

// The tables live at namespace scope, not as `constexpr` locals: GCC at -O2
// and -O3 copied a local table onto the stack for every byte.
template <typename Crc, Crc Polynomial>
inline constexpr auto crc_nibble_table_reflected_v = make_crc_nibble_table_reflected<Crc, Polynomial>();

template <typename Crc, Crc Polynomial>
inline constexpr auto crc_nibble_table_forward_v = make_crc_nibble_table_forward<Crc, Polynomial>();

/// One byte through a reflected nibble table.
template <typename Crc, Crc Polynomial>
constexpr Crc crc_update_byte_reflected(Crc crc, std::uint8_t byte) noexcept {
  constexpr const auto& table = crc_nibble_table_reflected_v<Crc, Polynomial>;
  crc = static_cast<Crc>(crc ^ byte);
  crc = static_cast<Crc>((crc >> 4u) ^ table.entries[crc & Crc{0x0F}]);
  crc = static_cast<Crc>((crc >> 4u) ^ table.entries[crc & Crc{0x0F}]);
  return crc;
}

/// One byte through a forward nibble table.
template <typename Crc, Crc Polynomial>
constexpr Crc crc_update_byte_forward(Crc crc, std::uint8_t byte) noexcept {
  constexpr unsigned width = sizeof(Crc) * 8u;
  constexpr const auto& table = crc_nibble_table_forward_v<Crc, Polynomial>;

  crc = static_cast<Crc>(crc ^ static_cast<Crc>(static_cast<Crc>(byte) << (width - 8u)));
  crc = static_cast<Crc>(static_cast<Crc>(crc << 4u) ^ table.entries[(crc >> (width - 4u)) & Crc{0x0F}]);
  crc = static_cast<Crc>(static_cast<Crc>(crc << 4u) ^ table.entries[(crc >> (width - 4u)) & Crc{0x0F}]);
  return crc;
}

/// True for a `char` or `const char` array. Not a volatile one: the scan reads
/// it as plain `char`, and `crc_fold` takes no volatile pointer.
template <typename S>
inline constexpr bool is_crc_char_array_v =
    std::is_array_v<S> && std::is_same_v<std::remove_const_t<std::remove_extent_t<S>>, char>;

/// True for a `char*` or `const char*`.
template <typename S>
inline constexpr bool is_crc_char_pointer_v = std::is_same_v<S, const char*> || std::is_same_v<S, char*>;

template <typename S>
inline constexpr bool crc_text_refused_v = false;

// A pointer has no bound: a scan for its NUL reads past a buffer that has
// none. An array is scanned only up to its extent.
#define METL_DETAIL_CRC_TEXT_MESSAGE                                                             \
  "metl::crc8/crc16/crc32 do not take a char pointer: give the length, as crc32(text, length), " \
  "or pass a span<const std::uint8_t>. A NUL scan reads past an unterminated buffer."

/// @brief Characters of a `char[N]` before its first NUL, never past N. constexpr.
template <std::size_t N>
constexpr std::size_t bounded_c_string_length(const char (&text)[N]) noexcept {
  std::size_t length = 0;
  while (length < N && text[length] != '\0') {
    ++length;
  }
  return length;
}

/// @brief Fold a byte span into a CRC register using a per-width update step.
/// @tparam Crc    The CRC register type (std::uint8_t / std::uint16_t / std::uint32_t).
/// @tparam Update Callable `Crc(Crc, std::uint8_t)` applying one byte to the register.
/// @return `crc ^ final_xor` after every byte has been folded in.
template <typename Crc, typename Update>
constexpr Crc crc_fold(span<const std::uint8_t> bytes, Crc initial, Crc final_xor, Update update) noexcept {
  Crc crc = initial;
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    crc = update(crc, bytes[i]);
  }
  return static_cast<Crc>(crc ^ final_xor);
}

/// @brief Fold `length` characters into a CRC register. constexpr, where a
///        `const void*` buffer is not: a constant expression cannot cast to bytes.
template <typename Crc, typename Update>
constexpr Crc crc_fold(
    const char* text, std::size_t length, Crc initial, Crc final_xor, Update update) noexcept {
  Crc crc = initial;
  for (std::size_t i = 0; i < length; ++i) {
    crc = update(crc, static_cast<std::uint8_t>(text[i]));
  }
  return static_cast<Crc>(crc ^ final_xor);
}

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
