#pragma once
/// @file
/// @brief The elements, size and comparator of `flat_map` and `flat_set`.
///
/// Its own class so that the container's destructor can be trivial
/// (detail/destroy_layer.hpp).
///
/// Progress guarantee: wait-free, bounded by `Capacity`.
#include "metl/config.hpp"
#include "metl/detail/abi.hpp"
#include "metl/detail/array_storage.hpp"
#include "metl/detail/capacity_storage.hpp"
#include "metl/detail/ebo_pair.hpp"
#include "metl/detail/in_use.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

// Elements live in one aligned byte buffer reached as a single Value[Capacity]
// array object, so data() + i is in-array arithmetic (the reasoning is in
// detail/array_storage.hpp). array_storage::data() goes through a
// reinterpret_cast, which is never constant-evaluable, so nothing that reaches
// it is constexpr.
template <typename Value, std::size_t Capacity, typename Compare>
class sorted_table : capacity_storage<array_storage<Value, Capacity>> {
  using storage_holder = capacity_storage<array_storage<Value, Capacity>>;

 public:
  /// Empty, with the given comparator, or a value-initialized one for
  /// `value_initialized_functor_t`.
  template <typename C>
  explicit constexpr sorted_table(C&& compare) noexcept(
      std::is_nothrow_constructible_v<ebo_pair<Compare, std::size_t>, C&&, std::size_t>)
      : comp_size(std::forward<C>(compare), std::size_t{0}) {
    this->zero_storage_for_constant_init();
  }
  ~sorted_table() = default;
  sorted_table(const sorted_table&) = delete;
  sorted_table& operator=(const sorted_table&) = delete;
  sorted_table(sorted_table&&) = delete;
  sorted_table& operator=(sorted_table&&) = delete;

  using storage_holder::storage;

  void clear() noexcept {
    // From the back, in place, as fixed_vector::pop_back: the last element never
    // needs relocating, so nothing is moved and nothing here can throw. The size
    // drops before each destructor runs, so a destructor that erases its own
    // element from this container finds it already gone.
    while (comp_size.value > 0) {
      METL_DETAIL_REMOVES(*this)
      METL_DETAIL_RUNS(code, *this, removed)
      --comp_size.value;
      storage().data()[comp_size.value].~Value();
    }
  }

  // The comparator shares a member with the size, so an empty one takes no
  // room (detail/ebo_pair.hpp, #318).
  ebo_pair<Compare, std::size_t> comp_size;
  METL_DETAIL_IN_USE_MEMBER
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
