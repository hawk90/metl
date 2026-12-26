#pragma once

/// @file
/// @brief Progress guarantees for `metl::fixed_priority_queue` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `push`, `pop`, `emplace`, `try_*` | wait-free, bounded by `Capacity` and `Compare` |
///   | `top`, `size`, `empty`, `full` | wait-free, bounded |
///   | `erase_if` | wait-free, bounded by `Capacity`, the predicate and `Compare` |
///   | `clear`, destructor | wait-free, bounded by `size()` |
///   | `swap` | wait-free, bounded by the larger `size()` |

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/ebo_pair.hpp"
#include "metl/detail/functor_move.hpp"
#include "metl/detail/in_use.hpp"
#include "metl/detail/nothrow_call.hpp"
#include "metl/fixed_vector.hpp"
#include "metl/span.hpp"

#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Fixed-capacity binary heap: the largest element per @c Compare is always
///        on top. No heap allocation; storage is inline.
///
/// The shape `std::priority_queue` has, with METL's contracts. Backed by a
/// `fixed_vector`, so the same inline storage, ASan tail poisoning and
/// construct/destroy discipline apply.
///
/// **Progress guarantee (SCOPE.md I3): wait-free, bounded.** `push`/`emplace`/`pop`
/// each touch at most `floor(log2(Capacity))` levels, and `Capacity` is a
/// compile-time constant, so the worst case is known at compile time — there is no
/// rehash cliff and no reallocation. The one thing METL cannot bound for you is
/// @c Compare itself: it is invoked O(log Capacity) times per operation, so a
/// comparator with an unbounded body makes the whole operation unbounded.
///
/// **Ordering is a max-heap by default**, like `std::priority_queue`. For a
/// min-heap — the usual case for deadlines and timers — pass `std::greater<T>`:
/// @code
/// metl::fixed_priority_queue<deadline, 16, std::greater<deadline>> timers;
/// @endcode
///
/// **Not stable.** Elements that compare equivalent come out in an unspecified
/// order, and that order may differ between two queues built from the same
/// insertions. If you need a tiebreak, put it in the element and in @c Compare.
///
/// @par Reference invalidation
/// `push`/`emplace`, `pop` and `erase_if` may move any element, so every
/// reference, including one from `top()`, is invalid after any of them. `clear`
/// and `swap` invalidate all.
///
/// @par Exceptions
/// With exceptions enabled, if the comparator, an element move or `erase_if`'s
/// predicate throws during `push`, `emplace`, their `try_` forms, `pop` or
/// `erase_if`, the heap order can no longer be trusted, so the queue is cleared
/// before the exception propagates: it is empty, not out of order. A predicate
/// that throws on the first element clears every element. If constructing the
/// new element throws, the queue is unchanged. This is the rule
/// `flat_map` and `flat_set` follow. If an element move throws while the whole
/// queue is moved, the source is cleared for the same reason.
///
/// @tparam T Element type. Must be move-constructible and move-assignable: a heap
///           has to move elements between slots to restore its invariant.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
/// @tparam Compare Strict weak ordering. `comp(a, b) == true` means "a comes out
///                 after b". A `std::less` you specialize for your element must not
///                 throw if its `<` is `noexcept`: pop() would end in
///                 `std::terminate` (#834).
/// @note Moving from a container, by construction or assignment, leaves the source
///       valid but unspecified, as std's containers do: `clear()` it or assign to it
///       before relying on what it holds. Every pointer, reference and iterator into
///       the source is invalidated, and none carries over to the destination, unlike
///       with `std::vector`.
///       The comparator is copied, not moved, so the source keeps a working one
///       (#691); a move-only comparator is moved.
template <typename T, std::size_t Capacity, typename Compare = std::less<T>>
class fixed_priority_queue {
  static_assert(std::is_move_constructible_v<T>,
                "fixed_priority_queue<T> requires a move-constructible T: restoring the heap "
                "invariant moves elements between slots");
  static_assert(std::is_move_assignable_v<T>,
                "fixed_priority_queue<T> requires a move-assignable T: restoring the heap "
                "invariant moves elements between slots");
  // Child index is 2*i+1 with i <= Capacity-1, so the largest index computed is
  // 2*Capacity-1. Refuse a capacity where that would wrap rather than silently
  // indexing garbage.
  static_assert(Capacity <= (static_cast<std::size_t>(-1) - 1) / 2,
                "fixed_priority_queue Capacity is too large: the child index 2*i+1 would "
                "overflow size_type");

 public:
  using value_type = T;
  using size_type = std::size_t;
  using const_reference = const T&;
  using value_compare = Compare;

 private:
  // Declared ahead of the noexcept-specifiers that name it: GCC 10 and
  // older do not look ahead in the class there.
  // Whether the comparator can throw. std::less / std::greater do not declare
  // their call operator noexcept, so detail::nothrow_binary_call looks through
  // them to the operator they apply: pop() on a queue of int -- or of any type
  // whose `<` is noexcept -- keeps its noexcept.
  static constexpr bool comparator_cannot_throw = detail::nothrow_binary_call_v<Compare, const T&, const T&>;
  static constexpr bool swap_cannot_throw =
      std::is_nothrow_swappable_v<fixed_vector<T, Capacity>> && std::is_nothrow_swappable_v<Compare>;

 public:
  /// Constructs an empty queue with a default-constructed comparator.
  // noexcept follows Compare: a bare `noexcept` would report nothrow for a
  // throwing comparator and terminate when its constructor throws.
  constexpr fixed_priority_queue() noexcept(std::is_nothrow_default_constructible_v<Compare>) = default;

  /// Constructs an empty queue with an explicit comparator (for stateful ones).
  explicit fixed_priority_queue(const Compare& comp) : comp_storage_(comp) {}

  /// Returns true if the queue holds no elements.
  METL_NODISCARD constexpr bool empty() const noexcept { return elements().empty(); }
  /// Returns true if the queue has reached its fixed capacity.
  METL_NODISCARD constexpr bool full() const noexcept { return elements().full(); }
  /// Returns the number of elements currently queued.
  METL_NODISCARD constexpr size_type size() const noexcept { return elements().size(); }
  /// Returns the fixed capacity (`Capacity`).
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }

  /// @brief The greatest element per @c Compare.
  /// @pre Queue is non-empty; asserts and aborts otherwise. Check `empty()` first.
  /// @note Const-only, deliberately, and unlike `fixed_stack::top()`. Handing out a
  ///       mutable reference would let a caller change the key the heap is ordered
  ///       by, silently breaking the invariant for every later operation with no
  ///       diagnostic. `std::priority_queue::top()` is const for the same reason.
  ///       To change the top element's priority: `pop()`, adjust, `push()`.
  METL_NODISCARD const_reference top() const noexcept { return elements().front(); }

  /// @brief Constructs an element in place if there is room.
  /// @return true on success; false if the queue is full (contents unchanged).
  template <typename... Args>
  METL_NODISCARD bool try_emplace(Args&&... args) {
    if (!elements().try_emplace_back(std::forward<Args>(args)...)) {
      return false;
    }
    keep_heap_or_clear([this] { sift_up(elements().size() - 1); });
    return true;
  }

  /// @brief Constructs an element in place.
  /// @pre Queue is not full; overflow asserts and aborts. Use try_emplace otherwise.
  /// @note Returns void, unlike `fixed_stack::emplace`. The new element is sifted
  ///       into position immediately, so its slot is not the one it was constructed
  ///       in — a returned reference would point at whatever the sift moved there.
  template <typename... Args>
  void emplace(Args&&... args) {
    elements().emplace_back(std::forward<Args>(args)...);
    keep_heap_or_clear([this] { sift_up(elements().size() - 1); });
  }

  /// Pushes a copy of `value` if there is room; false when full (contents unchanged).
  METL_NODISCARD bool try_push(const T& value) { return try_emplace(value); }
  /// Pushes `value` by move if there is room; false when full (`value` is not moved from).
  METL_NODISCARD bool try_push(T&& value) { return try_emplace(std::move(value)); }

  /// Pushes a copy of `value`.
  /// @pre Queue is not full; overflow asserts and aborts. See the note on `emplace`
  ///      for why this returns void.
  void push(const T& value) { emplace(value); }
  /// Pushes `value` by move.
  /// @pre Queue is not full; overflow asserts and aborts.
  void push(T&& value) { emplace(std::move(value)); }

  /// @brief Removes the greatest element.
  /// @pre Queue is non-empty; asserts and aborts otherwise.
  /// @note No `try_pop`: on a single-threaded container `if (!q.empty()) q.pop();`
  ///       is already an exact, non-racy pre-check (SCOPE.md section 9, R5).
  /// @note `noexcept` only when nothing `pop` calls can throw: the sift moves
  ///       elements by move-construction AND move-assignment (`swap_slots`) and
  ///       calls the comparator. All three are in the condition, so a throwing
  ///       move constructor or comparator reaches the clear-and-rethrow below
  ///       instead of terminating the program.
  void pop() noexcept(std::is_nothrow_move_assignable_v<T> && std::is_nothrow_move_constructible_v<T> &&
                      comparator_cannot_throw) {
    // Never stripped: the index arithmetic below underflows on an empty queue and
    // METL_ASSERT is removed at low hardening levels.
    METL_HARDEN(!elements().empty());
    keep_heap_or_clear([this] {
      const size_type last = elements().size() - 1;
      if (last != 0) {
        METL_DETAIL_REMOVES(elements())
        METL_DETAIL_RUNS(code, elements(), any)
        elements()[0] = std::move(elements()[last]);
      }
      elements().pop_back();
      if (!elements().empty()) {
        sift_down(0);
      }
    });
  }

  /// Removes all elements.
  void clear() noexcept { elements().clear(); }

  /// @brief Swaps contents and comparators with @p other, element by element (see
  ///        `fixed_vector::swap`).
  /// @note If an element's move or swap, or the comparators' swap, throws part-way,
  ///       neither array is a heap any more, so both queues are cleared before the
  ///       exception propagates, as for any other step that reorders the heap.
  void swap(fixed_priority_queue& other) noexcept(swap_cannot_throw) {
    if (this == &other) {
      return;
    }
#if !METL_NO_EXCEPTIONS
    if constexpr (!swap_cannot_throw) {
      try {
        swap_contents(other);
      } catch (...) {
        comp_storage_.value.discard();
        other.comp_storage_.value.discard();
        throw;
      }
      return;
    }
#endif
    swap_contents(other);
  }

  /// @brief Removes every element satisfying @p pred, then restores the heap.
  /// @return How many elements were removed.
  /// @note This is the only way to remove something that is not on top, and it is
  ///       deliberately O(Capacity) rather than O(log Capacity): a heap has no
  ///       ordering to search by, so finding the victims is a full scan either way.
  ///       Still bounded at compile time, so I3 holds. Compacting first and
  ///       re-heapifying by Floyd's method keeps it O(n) moves.
  /// @warning @p pred must neither modify nor read the queue: the elements are
  ///          being moved together while it runs.
  template <typename Pred>
  size_type erase_if(Pred pred) {
    const size_type before = elements().size();
    size_type write = 0;
    keep_heap_or_clear([&] {
      {
        METL_DETAIL_REMOVES(elements())
        METL_DETAIL_RUNS(code, elements(), any)
        for (size_type read = 0; read < before; ++read) {
          if (!pred(static_cast<const T&>(elements()[read]))) {
            if (write != read) {
              elements()[write] = std::move(elements()[read]);
            }
            ++write;
          }
        }
      }
      while (elements().size() > write) {
        elements().pop_back();
      }
      heapify();
    });
    return before - write;
  }

  /// @brief Read-only view of the underlying heap array, in heap order.
  /// @note Heap order is **not** sorted order — only `as_span()[0]` is meaningful as
  ///       "the greatest". Exposed for tests, invariant checks and serialisation,
  ///       not as an iteration order.
  METL_NODISCARD span<const T> as_span() const noexcept { return elements().as_span(); }

 private:
  // The heap array. Its move empties the source also when an element's move
  // throws part-way: fixed_vector's own would keep the moved-from elements,
  // which are no longer in heap order.
  struct heap_array : fixed_vector<T, Capacity> {
    heap_array() = default;
    heap_array(const heap_array&) = default;
    heap_array& operator=(const heap_array&) = default;
    heap_array(heap_array&& other) noexcept(std::is_nothrow_move_constructible_v<T>) : heap_array() {
      take_from(other);
    }
    heap_array& operator=(heap_array&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
      if (this != &other) {
        this->clear();
        take_from(other);
      }
      return *this;
    }
    ~heap_array() = default;

    void discard() noexcept { this->discard_elements(); }

   private:
    void take_from(heap_array& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
#if METL_NO_EXCEPTIONS
      append_from(other);
#else
      if constexpr (std::is_nothrow_move_constructible_v<T>) {
        append_from(other);
      } else {
        try {
          append_from(other);
        } catch (...) {
          other.discard();
          throw;
        }
      }
#endif
      other.clear();
    }
    void append_from(heap_array& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
      METL_DETAIL_RUNS(code, other, any)
      for (auto& value : other) {
        this->emplace_back(static_cast<T&&>(value));
      }
    }
  };

  // The body of swap, without its clear-both-on-throw.
  void swap_contents(fixed_priority_queue& other) noexcept(swap_cannot_throw) {
    using std::swap;
    swap(compare(), other.compare());
    elements().swap(other.elements());
  }

  /// Runs a step that reorders the heap. If an element move or the comparator
  /// throws part-way, the heap property is gone and later pops would come out in
  /// the wrong order, so the queue is cleared before rethrowing -- the same rule
  /// as flat_map. Under METL_NO_EXCEPTIONS it is a plain call.
  template <typename Step>
  void keep_heap_or_clear(Step step) {
#if METL_NO_EXCEPTIONS
    step();
#else
    try {
      step();
    } catch (...) {
      comp_storage_.value.discard();
      throw;
    }
#endif
  }

  /// True if `b` comes out before `a`. The elements are passed as const, as
  /// comparator_cannot_throw asks about them: a comparator can take non-const
  /// arguments in an overload that throws, out of a noexcept pop() (#794).
  METL_NODISCARD bool outranked(const T& a, const T& b) noexcept(comparator_cannot_throw) {
    METL_DETAIL_RUNS(code, elements(), any)
    return static_cast<bool>(compare()(a, b));
  }

  /// Move the element at `index` toward the root until its parent outranks it.
  void sift_up(size_type index) {
    while (index > 0) {
      const size_type parent = (index - 1) / 2;
      if (!outranked(elements()[parent], elements()[index])) {
        return;  // parent already outranks the child: done
      }
      swap_slots(parent, index);
      index = parent;
    }
  }

  /// Move the element at `index` toward the leaves until both children are outranked.
  void sift_down(size_type index) {
    const size_type count = elements().size();
    for (;;) {
      const size_type left = (2 * index) + 1;
      if (left >= count) {
        return;  // no children
      }
      const size_type right = left + 1;
      size_type best = left;
      if (right < count && outranked(elements()[left], elements()[right])) {
        best = right;
      }
      if (!outranked(elements()[index], elements()[best])) {
        return;  // already outranks the better child: done
      }
      swap_slots(index, best);
      index = best;
    }
  }

  /// Floyd's build-heap: sift down every internal node, deepest first. O(n);
  /// pushing the n elements one by one would be O(n log n).
  void heapify() {
    size_type index = elements().size() / 2;
    while (index > 0) {
      --index;
      sift_down(index);
    }
  }

  /// Three moves rather than a hole-shifting sift. Capacity is bounded and small,
  /// so the depth is a handful of levels; the extra moves cost less than the
  /// subtlety of a hole-based implementation would.
  void swap_slots(size_type a, size_type b) {
    METL_DETAIL_RUNS(code, elements(), any)
    T temporary = std::move(elements()[a]);
    elements()[a] = std::move(elements()[b]);
    elements()[b] = std::move(temporary);
  }

  constexpr fixed_vector<T, Capacity>& elements() noexcept { return comp_storage_.value; }
  constexpr const fixed_vector<T, Capacity>& elements() const noexcept { return comp_storage_.value; }
  constexpr Compare& compare() noexcept { return comp_storage_.functor().get(); }
  constexpr const Compare& compare() const noexcept { return comp_storage_.functor().get(); }

  // The comparator's slot is copied on move, so a moved-from queue keeps a
  // working comparator (#691), and value-initializes it, so a
  // default-initialized queue holds no indeterminate state (#574). An empty
  // comparator takes no room beside the elements (detail/ebo_pair.hpp, #318).
  detail::ebo_pair<detail::functor_slot<Compare>, heap_array> comp_storage_;
};

/// Swaps the contents of two priority queues of the same type, capacity and
/// comparator. Declared only for a swappable `T` and `Compare`; otherwise
/// `using std::swap; swap(a, b)` still finds std::swap, which moves both whole
/// containers.
template <typename T,
          std::size_t N,
          typename Compare,
          std::enable_if_t<std::is_swappable_v<T> && std::is_swappable_v<Compare>, int> = 0>
inline void swap(fixed_priority_queue<T, N, Compare>& a,
                 fixed_priority_queue<T, N, Compare>& b) noexcept(noexcept(a.swap(b))) {
  a.swap(b);
}

METL_DETAIL_ABI_END
}  // namespace metl
