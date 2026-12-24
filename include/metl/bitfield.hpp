#pragma once

/// @file
/// @brief Progress guarantees for `metl::bitfield` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | every operation in this header | wait-free, bounded |
///
/// Extraction and insertion are a shift and a mask against constants known at
/// compile time. There is no loop, and no dependence on the value being read or
/// written.

#include "metl/compiler.hpp"
#include "metl/detail/abi.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/detail/low_bits.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

namespace detail {
// Not constexpr, on purpose: a constant evaluation that reaches this call is
// not a constant expression, so a too-wide constant value fails to compile.
inline void bitfield_value_too_wide() noexcept {}
}  // namespace detail

/// @brief Compile-time bitfield packed into an unsigned integer for register-style access.
/// @tparam Lsb Bit position of the field's least significant bit within the storage word.
/// @tparam Width Field width in bits; must be > 0.
/// @tparam T Unsigned integral storage type, not `bool` (defaults to `std::uint32_t`).
/// @pre `T` is unsigned integral other than `bool`, `Width > 0`, and
///      `Lsb + Width <= sizeof(T) * 8` (enforced by static_assert).
/// @note All operations are constexpr and heap-free, so the mask and shifted values fold to
///       immediates in optimized code.
template <std::size_t Lsb, std::size_t Width, typename T = std::uint32_t>
struct bitfield {
  static_assert(std::is_integral_v<T>, "bitfield T must be integral");
  static_assert(std::is_unsigned_v<T>, "bitfield T must be unsigned");
  static_assert(!std::is_same_v<std::remove_cv_t<T>, bool>,
                "bitfield T must not be bool: ~mask on a bool is always true, so insert cannot clear a bit");
  static_assert(Width > 0, "bitfield Width must be > 0");
  // Written so it cannot wrap: `Lsb + Width` overflows size_t for a huge Lsb and
  // would then pass.
  static_assert(Width <= sizeof(T) * 8 && Lsb <= (sizeof(T) * 8) - Width,
                "bitfield Lsb + Width exceeds storage size");

  static constexpr std::size_t lsb = Lsb;
  static constexpr std::size_t width = Width;

  // low_bits handles a full-width field, where (T{1} << Width) would shift by
  // the type's width (undefined).
  static constexpr T mask = static_cast<T>(detail::low_bits<T>(Width) << Lsb);

  /// @brief Reads the field out of a full storage word, right-aligned.
  /// @param value The whole storage word.
  /// @return The field bits shifted down to bit 0.
  METL_NODISCARD static constexpr T extract(T value) noexcept {
    return static_cast<T>((value & mask) >> Lsb);
  }

  /// @brief True if `field_val` fits in `Width` bits, so `insert` and `encode` keep it whole.
  /// @warning `field_val` is converted to `T` first: a value wider than `T` loses
  ///          its high bits and can then fit. Range-check it before the call.
  METL_NODISCARD static constexpr bool fits(T field_val) noexcept {
    // A mask, not `field_val <= max`: for a full-width field that comparison is
    // always true, which GCC's -Wtype-limits reports.
    return static_cast<T>(field_val & static_cast<T>(~detail::low_bits<T>(Width))) == T{0};
  }

  /// @brief Returns `value` with this field replaced by `field_val`.
  /// @param value The existing storage word.
  /// @param field_val The right-aligned field value to write.
  /// @return The updated storage word.
  /// @note A `field_val` wider than `Width` bits is a compile error where the call is constant-evaluated
  ///       (`constexpr`, `constinit`, a template argument). At run time its bits above `Width` are masked
  ///       off with no check, so test a run-time value with `fits` first. A namespace-scope `const`
  ///       (not `constexpr`) word initialized with a too-wide value is not an error: it is initialized
  ///       at run time instead, masked.
  METL_NODISCARD static constexpr T insert(T value, T field_val) noexcept {
    if (detail::in_constant_evaluation() && !fits(field_val)) {
      detail::bitfield_value_too_wide();
    }
    return static_cast<T>((value & static_cast<T>(~mask)) | (static_cast<T>(field_val << Lsb) & mask));
  }

  /// @brief Shifts and masks a right-aligned value into this field's position (no other bits set).
  /// @param field_val The right-aligned field value to encode.
  /// @return A storage word containing only this field's bits.
  /// @note A too-wide `field_val` is handled as by `insert`: a compile error where constant-evaluated,
  ///       masked off at run time.
  METL_NODISCARD static constexpr T encode(T field_val) noexcept {
    if (detail::in_constant_evaluation() && !fits(field_val)) {
      detail::bitfield_value_too_wide();
    }
    return static_cast<T>(static_cast<T>(field_val << Lsb) & mask);
  }

  /// @brief Like `encode`, but takes a scoped/unscoped enum value.
  /// @tparam E An enum type (enforced by static_assert).
  /// @param e The enum value to encode into this field.
  /// @return A storage word containing only this field's bits.
  /// @note A too-wide `e` is handled as by `insert`, also when its underlying type is wider than `T`.
  template <typename E>
  METL_NODISCARD static constexpr T encode_enum(E e) noexcept {
    static_assert(std::is_enum_v<E>, "encode_enum requires an enum type");
    // Before the cast to T, which can turn a too-wide value into one that fits.
    using underlying = std::underlying_type_t<E>;
    if (detail::in_constant_evaluation() &&
        static_cast<underlying>(static_cast<T>(e)) != static_cast<underlying>(e)) {
      detail::bitfield_value_too_wide();
    }
    return encode(static_cast<T>(e));
  }

  /// @brief Extracts this field from a storage word and returns it as an enum value.
  /// @tparam E An enum type (enforced by static_assert).
  /// @param value The whole storage word.
  /// @return The field value cast to `E`.
  template <typename E>
  METL_NODISCARD static constexpr E extract_enum(T value) noexcept {
    static_assert(std::is_enum_v<E>, "extract_enum requires an enum type");
    return static_cast<E>(extract(value));
  }
};

/// @brief `bitfield` alias with `std::uint8_t` storage.
template <std::size_t Lsb, std::size_t Width>
using bitfield_u8 = bitfield<Lsb, Width, std::uint8_t>;

/// @brief `bitfield` alias with `std::uint16_t` storage.
template <std::size_t Lsb, std::size_t Width>
using bitfield_u16 = bitfield<Lsb, Width, std::uint16_t>;

/// @brief `bitfield` alias with `std::uint32_t` storage.
template <std::size_t Lsb, std::size_t Width>
using bitfield_u32 = bitfield<Lsb, Width, std::uint32_t>;

/// @brief `bitfield` alias with `std::uint64_t` storage.
template <std::size_t Lsb, std::size_t Width>
using bitfield_u64 = bitfield<Lsb, Width, std::uint64_t>;

METL_DETAIL_ABI_END
}  // namespace metl
