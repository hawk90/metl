#pragma once
/// @file
/// @brief Destroys a run of elements that may have one dead slot in it.
///
/// What a container does when an operation throws part-way and its elements no
/// longer follow its rule. The order matters, and every container keeps it:
/// first it says it is empty, then it destroys. An element's destructor may
/// call back, to unregister itself say. A container that still counted its
/// elements would search a broken order, could read the dead slot, and would
/// destroy the caller's element a second time.
///
/// Progress guarantee: wait-free, bounded by the length of the run.
#include "metl/detail/abi.hpp"

#include <cstddef>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @brief Destroys `data[0, end)` but for `data[dead]`; `dead == end` when
///        every slot holds an element.
/// @pre The container already reports itself empty.
template <typename T>
void destroy_except(T* data, std::size_t end, std::size_t dead) noexcept {
  for (std::size_t i = 0; i < end; ++i) {
    if (i != dead) {
      data[i].~T();
    }
  }
}

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
