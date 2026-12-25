#pragma once
/// @file
/// @brief Removes an element from a run and closes the gap by
///        construct-then-destroy, for `flat_map` and `flat_set`.
///
/// Relocation works for any element that can be moved into a new object, so also
/// for one that cannot be assigned, such as a pair with a const key.
///
/// The function takes the container's `array_storage`, not a pointer to its
/// elements. A pointer from `data()` is laundered, and GCC 14 for Cortex-M then
/// no longer sees that it points into the container and makes larger code.
///
/// Opening a gap for an insert is not shared: written as a function here it made
/// the insert of either container larger at `-O2` (#756).
///
/// Progress guarantee: wait-free, bounded by the number of elements moved.
#include "metl/config.hpp"
#include "metl/detail/destroy_except.hpp"
#include "metl/detail/in_use.hpp"

#include <cstddef>
#include <new>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @brief Removes element `index` and moves the elements after it one slot down.
///
/// The element leaves the container before its destructor runs: it is moved into
/// a local, the gap is closed and `size` updated, and only then does the local
/// die. An element whose destructor erases itself from the container (a
/// self-unregistering handle) then finds it gone instead of erasing a second
/// time. Its moved-from shell is destroyed during the shift, as every relocated
/// source is.
/// @note If moving an element down throws, exactly one slot is dead. The handler
///       sets `size` to 0, destroys every other element and lets the exception go
///       on: the elements no longer follow the container's order, so it ends up
///       empty, as after a throwing insert.
/// @pre `index < size`; `[0, size)` hold elements.
template <typename T, typename Owner, typename Storage>
void erase_relocating([[maybe_unused]] Owner& owner,
                      Storage& storage,
                      std::size_t& size,
                      std::size_t index) noexcept(std::is_nothrow_move_constructible_v<T>) {
  METL_DETAIL_REMOVES(owner)
  METL_DETAIL_RUNS(code, owner, any)
  T leaving(static_cast<T&&>(storage.data()[index]));
  storage.data()[index].~T();
  if constexpr (std::is_nothrow_move_constructible_v<T>) {
    for (std::size_t i = index; i + 1 < size; ++i) {
      ::new (storage.slot(i)) T(static_cast<T&&>(storage.data()[i + 1]));
      storage.data()[i + 1].~T();
    }
  } else {
    // The dead slot: [0, dead) and (dead, size) hold elements.
    std::size_t dead = index;
#if !METL_NO_EXCEPTIONS
    try {
#endif
      for (; dead + 1 < size; ++dead) {
        ::new (storage.slot(dead)) T(static_cast<T&&>(storage.data()[dead + 1]));
        storage.data()[dead + 1].~T();
      }
#if !METL_NO_EXCEPTIONS
    } catch (...) {
      const std::size_t end = size;
      size = 0;
      METL_DETAIL_RUNS_NOW(code, removed)
      destroy_except(storage.data(), end, dead);
      throw;
    }
#endif
  }
  --size;
  METL_DETAIL_RUNS_NOW(code, removed)
  // `leaving` is destroyed here, with the container already consistent.
  static_cast<void>(leaving);
}

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
