#pragma once

/// @file
/// @brief `std::array<T, N>` for `N > 0`, and an empty type for `N == 0`, for the
///        tables of `fsm` and `lookup_table` (#696).
///
/// How big a zero-length `std::array` is depends on the standard library.
/// libstdc++ makes it an empty struct of 1 B. libc++ reserves room for one `T`, so
/// that `data()` can point at something. `empty_array` is 1 B on both.
///
/// `lookup_table` stores an `array_or_empty_t`. `fsm` refers to its tables, and
/// holds an `empty_array` in place of a reference to a zero-length one. Both keep
/// `std::array` in their constructors' signatures and never index the empty form:
/// their element loops are under `if constexpr (N > 0)`.

#include "metl/detail/abi.hpp"

#include <array>
#include <cstddef>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @brief A table of no `T`s. It holds nothing, and is built from the
///        zero-length `std::array` that the owning class's constructor takes.
template <typename T>
struct empty_array {
  constexpr empty_array() noexcept = default;
  constexpr explicit empty_array(const std::array<T, 0>& /*entries*/) noexcept {}
};

template <typename T, std::size_t N>
using array_or_empty_t = std::conditional_t<N == 0, empty_array<T>, std::array<T, N>>;

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
