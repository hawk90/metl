#pragma once

/// @file
/// @brief Direct-initialize a mapped value for the maps' aggregate `value_type`.
///
/// `flat_map` and `static_unordered_map` store `value_type{key, value}`, an
/// aggregate: braces copy-initialize its members, so a narrowing conversion is
/// ill-formed and an `explicit` constructor is not considered. Their inserts
/// are constrained on `std::is_constructible` -- direct-initialization, as
/// `std::map`'s are -- so the mapped value must be direct-initialized too
/// (#750). The key already is: the inserts convert it first.
///
/// For a class type, `static_cast<T>(value)` is that direct-initialization, and
/// the prvalue it yields initializes the member without a move (C++17), so a
/// mapped type that cannot move still works where nothing else moves it
/// (#751). Any other type is direct-initialized into a local and returned, so
/// a narrowing conversion still draws a consumer's `-Wconversion`, as a
/// narrowing key does; a cast would hide it.

#include "metl/detail/abi.hpp"

#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

template <typename T, typename V>
constexpr T direct_init(V&& value) noexcept(std::is_nothrow_constructible_v<T, V&&>) {
  if constexpr (std::is_class_v<T> || std::is_union_v<T>) {
    return static_cast<T>(std::forward<V>(value));
  } else {
    T converted(std::forward<V>(value));
    return converted;
  }
}

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
