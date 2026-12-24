#pragma once

/// @file
/// @brief Progress guarantees for `metl::fixed_queue` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `push`, `pop`, `emplace`, `try_*`, `front`, `back` | wait-free, bounded |
///   | `size`, `empty`, `full` | wait-free, bounded |
///   | `clear`, destructor | wait-free, bounded by `size()` |
///   | `swap` | wait-free, bounded by the larger `size()` |
///
/// Push and pop are index arithmetic on a ring: nothing is shifted, nothing is
/// searched, and the cost does not depend on how full the queue is. `clear` runs
/// one destructor per live element, at most `Capacity` of them.
///
/// Single-threaded: this type does not synchronise. For a producer in an ISR and a
/// consumer in the main loop, use `metl::spsc_queue`. For other sharing with an ISR
/// on a single-core Cortex-M, wrap this in `metl::guarded` with `irq_lock`. Between
/// threads or cores, use `metl::mpmc_queue` or a lock policy for that target
/// (metl/lock.hpp).

#include "metl/compiler.hpp"
#include "metl/detail/abi.hpp"
#include "metl/ring_buffer.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// FIFO queue with a compile-time FIXED capacity, backed by a ring buffer.
///
/// Stores up to `Capacity` elements inline; performs NO heap allocation.
/// Pushing onto a full queue via push/emplace asserts and aborts; the `try_*`
/// variants return false instead. Popping/accessing an empty queue asserts.
/// Not thread-safe.
///
/// @par Reference invalidation
/// Elements never move: `push`/`emplace` invalidate nothing, and `pop`
/// invalidates only references to the element it removes, the one `front()`
/// returned. `clear` invalidates all.
///
/// @tparam T Element type.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
/// @note Moving from a container, by construction or assignment, leaves the source
///       valid but unspecified, as std's containers do: `clear()` it or assign to it
///       before relying on what it holds. Every pointer, reference and iterator into
///       the source is invalidated, and none carries over to the destination, unlike
///       with `std::vector`.
template <typename T, std::size_t Capacity>
class fixed_queue {
 public:
  using value_type = T;
  using size_type = std::size_t;
  using reference = T&;
  using const_reference = const T&;

  /// Constructs an empty queue.
  constexpr fixed_queue() noexcept = default;

  /// Returns true if the queue holds no elements.
  METL_NODISCARD constexpr bool empty() const noexcept { return storage_.empty(); }
  /// Returns true if the queue has reached its fixed capacity.
  METL_NODISCARD constexpr bool full() const noexcept { return storage_.full(); }
  /// Returns the number of elements currently queued.
  METL_NODISCARD constexpr size_type size() const noexcept { return storage_.size(); }
  /// Returns the fixed capacity (`Capacity`).
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }

  /// Returns a reference to the front (oldest) element.
  /// @pre Queue is non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference front() noexcept { return storage_.front(); }
  /// Returns a reference to the front (oldest) element.
  /// @pre Queue is non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference front() const noexcept { return storage_.front(); }

  /// Returns a reference to the back (newest) element.
  /// @pre Queue is non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference back() noexcept { return storage_.back(); }
  /// Returns a reference to the back (newest) element.
  /// @pre Queue is non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference back() const noexcept { return storage_.back(); }

  /// Constructs an element in place at the back if there is room.
  /// @return true on success; false if the queue is full (no assert).
  template <typename... Args>
  METL_NODISCARD bool try_emplace(Args&&... args) {
    return storage_.try_emplace_back(std::forward<Args>(args)...);
  }

  /// Constructs an element in place at the back and returns a reference to it.
  /// @pre Queue is not full; overflow asserts and aborts. Use try_emplace instead.
  template <typename... Args>
  reference emplace(Args&&... args) {
    return storage_.emplace_back(std::forward<Args>(args)...);
  }

  /// Enqueues a copy of `value` if there is room; returns false when full.
  METL_NODISCARD bool try_push(const T& value) { return storage_.try_push_back(value); }
  /// Enqueues `value` by move if there is room; returns false when full.
  METL_NODISCARD bool try_push(T&& value) { return storage_.try_push_back(static_cast<T&&>(value)); }

  /// Enqueues a copy of `value`.
  /// @pre Queue is not full; overflow asserts and aborts.
  reference push(const T& value) { return storage_.emplace_back(value); }
  /// Enqueues `value` by move.
  /// @pre Queue is not full; overflow asserts and aborts.
  reference push(T&& value) { return storage_.emplace_back(static_cast<T&&>(value)); }

  /// Removes the front (oldest) element.
  /// @pre Queue is non-empty; asserts and aborts otherwise.
  void pop() noexcept { storage_.pop_front(); }

  /// Removes all elements.
  void clear() noexcept { storage_.clear(); }

  /// Swaps contents with `other` element by element (see `ring_buffer::swap`).
  /// @note If an element's move or swap throws, both stay valid, holding
  ///       elements of either, and nothing leaks.
  void swap(fixed_queue& other) noexcept(std::is_nothrow_swappable_v<ring_buffer<T, Capacity>>) {
    storage_.swap(other.storage_);
  }

 private:
  ring_buffer<T, Capacity> storage_;
};

/// Swaps the contents of two queues of the same type and capacity.
/// Declared only for a swappable `T`; otherwise `using std::swap; swap(a, b)`
/// still finds std::swap, which moves both whole containers.
template <typename T, std::size_t N, std::enable_if_t<std::is_swappable_v<T>, int> = 0>
inline void swap(fixed_queue<T, N>& a, fixed_queue<T, N>& b) noexcept(noexcept(a.swap(b))) {
  a.swap(b);
}

METL_DETAIL_ABI_END
}  // namespace metl
