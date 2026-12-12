#pragma once

/// @file
/// @brief Progress guarantees for `metl::mmio` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `read`, `write` | wait-free, bounded -- one bus access |
///   | `modify`, the bit helpers | wait-free, bounded -- one read and one write, not atomic |
///
/// There is no loop here and no retry: each operation is a single `volatile` load
/// or store, and `modify` is one of each. What METL cannot state is how long a bus
/// access takes. A peripheral behind wait states, a slower APB clock domain, or a
/// bridge can make one register write cost many core cycles, and that number
/// belongs to the target's reference manual, not to this header. The guarantee METL
/// makes is the one it can keep: a fixed, data-independent number of accesses.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/register_access.hpp"

#include <cstdint>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

namespace detail {

// The bit operations work on the register's bits: for an enum register type,
// those of its underlying integer. A scoped enum has no `|`, `&` or `~`, so
// set_bits on an `enum class E : uint32_t` register failed inside this header,
// although the documentation lists enums as register types (#316).
template <typename T>
struct mmio_identity {
  using type = T;
};
template <typename T>
using mmio_bits_t =
    typename std::conditional_t<std::is_enum_v<T>, std::underlying_type<T>, mmio_identity<T>>::type;
// The bit helpers refuse a bool register, and an enum whose underlying type is
// bool: there `~mask` promotes to int and converts back to true, so clear_bits
// left the register at 1 (#576). They take any other integer, signed or not,
// or an enum of one; a float or pointer register has no bits to mask, and is
// refused here rather than by an operator error inside the helpers.
template <typename T>
inline constexpr bool mmio_has_bits_v = std::is_integral_v<std::remove_cv_t<mmio_bits_t<T>>> &&
                                        !std::is_same_v<std::remove_cv_t<mmio_bits_t<T>>, bool>;

template <typename T>
constexpr T mmio_set(T current, T bits) noexcept {
  using raw_type = mmio_bits_t<T>;
  return static_cast<T>(static_cast<raw_type>(static_cast<raw_type>(current) | static_cast<raw_type>(bits)));
}

template <typename T>
constexpr T mmio_clear(T current, T bits) noexcept {
  using raw_type = mmio_bits_t<T>;
  return static_cast<T>(static_cast<raw_type>(static_cast<raw_type>(current) &
                                              static_cast<raw_type>(~static_cast<raw_type>(bits))));
}

template <typename T>
constexpr T mmio_merge(T current, T mask, T value) noexcept {
  using raw_type = mmio_bits_t<T>;
  const auto cleared = static_cast<raw_type>(static_cast<raw_type>(current) &
                                             static_cast<raw_type>(~static_cast<raw_type>(mask)));
  return static_cast<T>(static_cast<raw_type>(
      cleared | static_cast<raw_type>(static_cast<raw_type>(value) & static_cast<raw_type>(mask))));
}

}  // namespace detail

/// @brief Typed memory-mapped register at a fixed address known at compile time.
///
/// All accesses route through `read_once` / `write_once` (volatile lvalues), so
/// reads and writes are not folded, reordered, or eliminated by the optimizer.
/// @tparam T Scalar register value type (e.g. `std::uint32_t`, or an enum), no
///         wider than `std::uintptr_t`.
/// @tparam Address Absolute peripheral address; must be aligned to `alignof(T)`.
/// @pre `Address % alignof(T) == 0` (enforced by static_assert): a misaligned
///      volatile access to a peripheral register is undefined behavior.
template <typename T, std::uintptr_t Address>
struct mmio_register {
  static_assert(std::is_scalar_v<T>,
                "mmio_register requires a scalar register type (an integer, enum, floating-point or "
                "pointer): a class has no copy from a volatile lvalue");
  // One bus access per read or write, as this header promises: a 64-bit T is
  // two on a 32-bit core (ldrd on M4; two ldr, high word first, on M0), so a
  // latching register tears.
  static_assert(sizeof(T) <= sizeof(std::uintptr_t),
                "mmio_register accesses at most a machine word: a wider T is two bus accesses, which a "
                "latching register sees torn. Use two word registers.");
  // A misaligned volatile access to a peripheral register is undefined
  // behavior. The address is a compile-time constant, so enforce it here.
  static_assert(Address % alignof(T) == 0, "mmio_register address must be aligned to alignof(T)");

  /// @brief The compile-time absolute register address.
  static constexpr std::uintptr_t address = Address;

  /// @brief Volatile read of the register. @return The current register value.
  METL_NODISCARD static T read() noexcept {
    return read_once<T>(reinterpret_cast<const volatile T*>(Address));
  }

  /// @brief Volatile write of the register. @param value New register value.
  static void write(T value) noexcept { write_once<T>(reinterpret_cast<volatile T*>(Address), value); }

  /// @brief Read-modify-write: bits selected by `mask` are replaced with the
  ///        corresponding bits of `value`; all other bits are preserved.
  /// @param mask Bits to update. @param value Source of the new bit values.
  static void modify(T mask, T value) noexcept {
    static_assert(
        detail::mmio_has_bits_v<T>,
        "mmio bit operations need an integer or enum T: a float or pointer register has no "
        "bits to mask, and on a bool, or an enum with a bool underlying type, ~mask is always true");
    write(detail::mmio_merge(read(), mask, value));
  }

  /// @brief Set (OR-in) the given bits. @param bits Bits to set.
  static void set_bits(T bits) noexcept {
    static_assert(
        detail::mmio_has_bits_v<T>,
        "mmio bit operations need an integer or enum T: a float or pointer register has no "
        "bits to mask, and on a bool, or an enum with a bool underlying type, ~mask is always true");
    write(detail::mmio_set(read(), bits));
  }

  /// @brief Clear the given bits. @param bits Bits to clear.
  static void clear_bits(T bits) noexcept {
    static_assert(
        detail::mmio_has_bits_v<T>,
        "mmio bit operations need an integer or enum T: a float or pointer register has no "
        "bits to mask, and on a bool, or an enum with a bool underlying type, ~mask is always true");
    write(detail::mmio_clear(read(), bits));
  }
};

/// @brief Runtime-address variant of `mmio_register`.
///
/// Same volatile-access semantics as `mmio_register`, but the address is held in
/// the instance and may be configured at runtime (e.g. when the same peripheral
/// block exists at several addresses).
/// @tparam T Scalar register value type (integer, enum, floating-point or
///         pointer). The bit operations need an integer or an enum, not `bool`.
template <typename T>
class mmio_ptr {
  static_assert(std::is_scalar_v<T>,
                "mmio_ptr requires a scalar register type (an integer, enum, floating-point or "
                "pointer): a class has no copy from a volatile lvalue");
  // One bus access per read or write, as this header promises: a 64-bit T is
  // two on a 32-bit core (ldrd on M4; two ldr, high word first, on M0), so a
  // latching register tears.
  static_assert(sizeof(T) <= sizeof(std::uintptr_t),
                "mmio_ptr accesses at most a machine word: a wider T is two bus accesses, which a "
                "latching register sees torn. Use two word registers.");

 public:
  /// @brief Construct from an integer address (volatile hardware pointer).
  /// @param address Absolute peripheral address.
  /// @pre `address % alignof(T) == 0` (checked by `METL_HARDEN`, at every level): a
  ///      misaligned volatile access is undefined behavior.
  /// @note Intentionally NOT constexpr: the integer-to-pointer reinterpret_cast
  ///       can never be a constant expression.
  explicit mmio_ptr(std::uintptr_t address) noexcept : addr_(reinterpret_cast<volatile T*>(address)) {
    METL_HARDEN(address % alignof(T) == 0);
  }

  /// @brief Construct from an existing volatile pointer.
  /// @param p Volatile pointer to the register.
  /// @pre `p` is aligned for `T` (checked by `METL_HARDEN`, at every level, outside
  ///      constant evaluation, where the compiler already rejects a misaligned one).
  explicit constexpr mmio_ptr(volatile T* p) noexcept : addr_(p) {
    if (!detail::in_constant_evaluation()) {
      METL_HARDEN(reinterpret_cast<std::uintptr_t>(p) % alignof(T) == 0);
    }
  }

  /// @brief Volatile read of the register. @return The current register value.
  METL_NODISCARD T read() const noexcept { return read_once<T>(addr_); }

  /// @brief Volatile write of the register. @param value New register value.
  void write(T value) const noexcept { write_once<T>(addr_, value); }

  /// @brief Read-modify-write: bits selected by `mask` take the corresponding
  ///        bits of `value`; all other bits are preserved.
  /// @param mask Bits to update. @param value Source of the new bit values.
  void modify(T mask, T value) const noexcept {
    static_assert(
        detail::mmio_has_bits_v<T>,
        "mmio bit operations need an integer or enum T: a float or pointer register has no "
        "bits to mask, and on a bool, or an enum with a bool underlying type, ~mask is always true");
    write(detail::mmio_merge(read(), mask, value));
  }

  /// @brief Set (OR-in) the given bits. @param bits Bits to set.
  void set_bits(T bits) const noexcept {
    static_assert(
        detail::mmio_has_bits_v<T>,
        "mmio bit operations need an integer or enum T: a float or pointer register has no "
        "bits to mask, and on a bool, or an enum with a bool underlying type, ~mask is always true");
    write(detail::mmio_set(read(), bits));
  }

  /// @brief Clear the given bits. @param bits Bits to clear.
  void clear_bits(T bits) const noexcept {
    static_assert(
        detail::mmio_has_bits_v<T>,
        "mmio bit operations need an integer or enum T: a float or pointer register has no "
        "bits to mask, and on a bool, or an enum with a bool underlying type, ~mask is always true");
    write(detail::mmio_clear(read(), bits));
  }

  /// @brief The underlying volatile pointer. @return Volatile pointer to the register.
  METL_NODISCARD constexpr volatile T* get() const noexcept { return addr_; }

 private:
  volatile T* addr_;
};

METL_DETAIL_ABI_END
}  // namespace metl
