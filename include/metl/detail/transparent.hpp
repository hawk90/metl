#pragma once

/// @file
/// @brief Shared detection traits for "transparent" hashers/comparators (nested
///        `is_transparent`). Internal detail utilities.

#include "metl/detail/abi.hpp"
#include "metl/type_traits.hpp"

#include <cstddef>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @brief Detect a "transparent" functor: a hasher or comparator that declares a
///        nested `is_transparent` type, opting into heterogeneous lookup.
///
/// This is the single canonical detector shared by @c static_unordered_map,
/// @c static_unordered_set, @c flat_map, and @c flat_set, so none of them carries
/// its own copy of this SFINAE idiom.
template <typename T, typename = void>
struct has_is_transparent : std::false_type {};

template <typename T>
struct has_is_transparent<T, std::void_t<typename T::is_transparent>> : std::true_type {};

template <typename T>
inline constexpr bool has_is_transparent_v = has_is_transparent<T>::value;

/// @brief A hash container's lookup is transparent only when BOTH the hasher and
///        the key-equality comparator are transparent.
template <typename Hash, typename KeyEqual>
inline constexpr bool is_transparent_v = has_is_transparent_v<KeyEqual> && has_is_transparent_v<Hash>;

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
