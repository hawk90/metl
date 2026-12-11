#pragma once

#include "metl/detail/abi.hpp"

#include <cstddef>
#include <new>
#include <type_traits>

/// @file
/// @brief `storage_for<T>`, a correctly aligned byte buffer for one `T`, and `remove_cvref_t`
///        (C++20's, for C++17). For every other trait use `<type_traits>`; `detail::` entries are
///        internal.

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Correctly aligned raw byte buffer for one `T`; a replacement for the deprecated
///        `std::aligned_storage`.
/// @tparam T The type the storage is sized and aligned for.
/// @note Access the object via `ptr()`/`ref()`, which `std::launder` for strict-aliasing safety.
///       Does not construct or destroy the `T`; that is the caller's responsibility.
template <typename T>
struct storage_for {
  alignas(T) unsigned char bytes[sizeof(T)];

  /// @brief Laundered pointer to the stored object.
  T* ptr() noexcept { return std::launder(reinterpret_cast<T*>(&bytes[0])); }
  /// @brief Laundered const pointer to the stored object.
  const T* ptr() const noexcept { return std::launder(reinterpret_cast<const T*>(&bytes[0])); }

  /// @brief Reference to the stored object (assumes it has been constructed).
  T& ref() noexcept { return *ptr(); }
  /// @brief Const reference to the stored object (assumes it has been constructed).
  const T& ref() const noexcept { return *ptr(); }

  /// @brief Raw address of the buffer, suitable for placement-new.
  void* addr() noexcept { return &bytes[0]; }
  /// @brief Raw const address of the buffer.
  const void* addr() const noexcept { return &bytes[0]; }
};

/// @brief Removes reference then cv-qualifiers (the C++20 `remove_cvref_t` for C++17).
template <typename T>
using remove_cvref_t = std::remove_cv_t<std::remove_reference_t<T>>;

namespace detail {

// Always true. Naming a template parameter in a static_assert condition
// defers the check to instantiation.
template <typename...>
inline constexpr bool dependent_true_v = true;

// T, or int when T is not an object type (a reference, function, array or
// void). A class that keeps its body in a base builds the base from this, so
// that its own METL_DETAIL_OBJECT_TYPE_MESSAGE static_assert is the only error
// for such a T, instead of the base failing first on a member it cannot form.
template <typename T>
using object_or_placeholder_t = std::conditional_t<std::is_object_v<T> && !std::is_array_v<T>, T, int>;

}  // namespace detail

METL_DETAIL_ABI_END
}  // namespace metl
