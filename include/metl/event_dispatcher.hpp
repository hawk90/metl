#pragma once

/// @file
/// @brief Progress guarantees for `metl::event_dispatcher` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `subscribe`, `try_subscribe`, `unsubscribe` | wait-free, bounded by `Capacity` |
///   | `clear`, `size`, `empty` | wait-free, bounded by `Capacity` |
///   | `dispatch` | bounded by `Capacity` **plus every listener's own cost** |
///
/// The listener table is a flat array of `Capacity` slots scanned linearly.
/// `subscribe` stops at the first free slot and `unsubscribe` at the matching id,
/// so neither is constant, but neither visits more than `Capacity` slots; `size`
/// and `empty` count the live slots and always visit all `Capacity`.
///
/// `dispatch` is the operation to think about: it walks the whole table and calls
/// each live listener, so its worst case is the sum of what the listeners do. This
/// header cannot bound that -- a listener that blocks blocks the dispatch, and
/// every later listener with it. If dispatch happens on a deadline, the bound is
/// something the listeners have to keep, not something the dispatcher can enforce.
///
/// Single-threaded: this type does not synchronise. Subscribing from an ISR while
/// the main loop dispatches is a data race, not a slow path.

#include "metl/config.hpp"
#include "metl/delegate.hpp"
#include "metl/optional.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

template <typename Signature, std::size_t Capacity>
class event_dispatcher;

/// @brief Fixed-capacity, single-threaded fan-out of an event to delegates.
///
/// Holds up to `Capacity` listeners in an inline array — no heap allocation.
/// Each listener is a non-owning `delegate`, so the bound targets must outlive
/// their subscription. Subscribing returns a `listener_id` used to
/// unsubscribe. Ids come from a 64-bit counter on every target, so they do not
/// repeat in practice: a stale id cannot unsubscribe a newer listener short of
/// 2^64 subscriptions. Id 0 is never issued; a slot whose
/// id is 0 is free.
/// @tparam Capacity Maximum number of simultaneous listeners.
/// @note Not thread-safe: subscribe/unsubscribe/dispatch must not run
///       concurrently.
template <typename R, typename... Args, std::size_t Capacity>
class event_dispatcher<R(Args...), Capacity> {
  static_assert(!(std::is_rvalue_reference_v<Args> || ...),
                "event_dispatcher cannot take an rvalue-reference parameter: one event is handed "
                "to every listener, so none of them may move from it. Take it by value or by "
                "const reference");

 public:
  using delegate_type = delegate<R(Args...)>;
  using size_type = std::size_t;

  /// @brief Opaque handle identifying a subscribed listener.
  ///
  /// Only the dispatcher makes a valid one. A default-constructed id is the
  /// invalid id, which no listener has and `unsubscribe` ignores. Ids compare
  /// with `==` and `!=` and carry nothing else. An id means something only to the
  /// dispatcher that returned it: each numbers its listeners from 1, so another
  /// dispatcher may remove its own listener with the same number.
  class listener_id {
   public:
    constexpr listener_id() noexcept = default;

    METL_NODISCARD friend constexpr bool operator==(listener_id lhs, listener_id rhs) noexcept {
      return lhs.value_ == rhs.value_;
    }
    METL_NODISCARD friend constexpr bool operator!=(listener_id lhs, listener_id rhs) noexcept {
      return lhs.value_ != rhs.value_;
    }

   private:
    friend class event_dispatcher;
    constexpr explicit listener_id(std::uint64_t value) noexcept : value_(value) {}
    std::uint64_t value_ = 0;
  };

  /// @brief Constructs an empty dispatcher with no listeners.
  constexpr event_dispatcher() noexcept : next_id_(1), slots_{} {}

  /// Neither copyable nor movable (#319). A copy would keep listeners the
  /// source later unsubscribes, and its ids would name unrelated listeners on
  /// the other; a move would leave every `listener_id` and RAII subscription
  /// pointing at the old address. Hold the dispatcher where it is used.
  event_dispatcher(const event_dispatcher&) = delete;
  event_dispatcher& operator=(const event_dispatcher&) = delete;
  event_dispatcher(event_dispatcher&&) = delete;
  event_dispatcher& operator=(event_dispatcher&&) = delete;
  ~event_dispatcher() = default;

  /// @brief Registers a listener; "full" is a programming error (SCOPE.md section 9, R1).
  /// @param listener Delegate to invoke on dispatch; its target must outlive
  ///        the subscription.
  /// @pre `listener` is not empty, and the dispatcher is not full; otherwise it
  ///      asserts. Use `try_subscribe` where full is recoverable.
  /// @return The new listener's id. Where the assert is compiled out, an empty
  ///         listener or a full dispatcher gives the invalid id and stores nothing.
  METL_NODISCARD listener_id subscribe(delegate_type listener) noexcept {
    const optional<listener_id> id = try_subscribe(listener);
    METL_ASSERT(id.has_value());
    return id.has_value() ? *id : listener_id{};
  }

  /// @brief Registers a listener, reporting a full dispatcher by return value.
  /// @param listener Delegate to invoke on dispatch; its target must outlive
  ///        the subscription.
  /// @pre `listener` is not empty; an empty one asserts, as in `subscribe`.
  /// @return The new listener's id, or nullopt if the dispatcher is at capacity.
  METL_NODISCARD optional<listener_id> try_subscribe(delegate_type listener) noexcept {
    // An empty listener is a programming error, not "full": nullopt means only
    // that the dispatcher is full.
    METL_ASSERT(static_cast<bool>(listener));
    if (!listener) {
      return nullopt;
    }

    for (size_type i = 0; i < Capacity; ++i) {
      if (slots_[i].id.value_ == 0) {
        slots_[i].listener = listener;
        slots_[i].id = listener_id{next_id_++};
        if (next_id_ == 0) {
          next_id_ = 1;  // wrapped: keep 0 unissued, it marks a free slot
        }
        return slots_[i].id;
      }
    }

    return nullopt;
  }

  /// @brief Removes a previously registered listener.
  /// @param id Handle returned by `try_subscribe` or `subscribe`.
  /// @return true if a matching active listener was found and removed.
  /// @note Plain name and discardable, like `erase` and `cancel`: the boolean
  ///       answers "was it there", it does not report a failure (SCOPE.md
  ///       section 9, R4).
  bool unsubscribe(listener_id id) noexcept {
    if (id.value_ == 0) {
      return false;  // never issued; would otherwise match a free slot
    }
    for (size_type i = 0; i < Capacity; ++i) {
      if (slots_[i].id.value_ == id.value_) {
        slots_[i].id = listener_id{0};
        slots_[i].listener = delegate_type();
        return true;
      }
    }

    return false;
  }

  /// @brief Removes all listeners.
  void clear() noexcept {
    for (size_type i = 0; i < Capacity; ++i) {
      slots_[i].id = listener_id{0};
      slots_[i].listener = delegate_type();
    }
  }

  /// @brief Returns the maximum number of listeners.
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }

  /// @brief Returns the number of currently active listeners.
  METL_NODISCARD size_type size() const noexcept {
    size_type count = 0;
    for (size_type i = 0; i < Capacity; ++i) {
      if (slots_[i].id.value_ != 0) {
        ++count;
      }
    }
    return count;
  }

  /// @brief Returns true when no listeners are registered.
  METL_NODISCARD bool empty() const noexcept { return size() == 0; }

  /// @brief Invokes every active listener with the given arguments.
  /// @note Listeners are called in slot order, not subscription order: a new
  ///       listener takes the first free slot, so it may be called before older
  ///       ones. Any return values are discarded.
  /// @note A listener may subscribe and unsubscribe, on this dispatcher too.
  ///       The event goes to the listeners subscribed when `dispatch` began
  ///       that are still subscribed when their turn comes: one subscribed
  ///       during the dispatch hears the next event, whichever slot it takes,
  ///       and one unsubscribed before its turn is not called. A `dispatch`
  ///       from inside a listener is a new event, with its own such set.
  void dispatch(Args... args) const {
    // Ids only grow, so "subscribed before this event began" is "id below the
    // next id at entry". It costs no RAM per slot, and holds short of 2^64
    // subscriptions, the bound the id scheme already rests on.
    const std::uint64_t first_unheard = next_id_;
    for (size_type i = 0; i < Capacity; ++i) {
      const std::uint64_t id = slots_[i].id.value_;
      if (id != 0 && id < first_unheard) {
        slots_[i].listener(args...);
      }
    }
  }

 private:
  // No separate `active` flag: id 0 is never issued, so it marks a free slot.
  // That keeps a slot at id + delegate (16 B on ARM32) instead of paying
  // 8-byte-alignment padding after a bool.
  struct slot {
    listener_id id;
    delegate_type listener;
  };

  std::uint64_t next_id_;
  // Capacity >= 1 here: a zero-capacity dispatcher is the specialisation below.
  slot slots_[Capacity];
};

// A dispatcher with no slots (#696). It holds nothing at all, so it is an
// empty class, where the general one above would keep a slot and the next id.
// Every subscription fails, as it does on a full dispatcher, and so nothing is
// ever dispatched.
template <typename R, typename... Args>
class event_dispatcher<R(Args...), 0> {
  static_assert(!(std::is_rvalue_reference_v<Args> || ...),
                "event_dispatcher cannot take an rvalue-reference parameter: one event is handed "
                "to every listener, so none of them may move from it. Take it by value or by "
                "const reference");

 public:
  using delegate_type = delegate<R(Args...)>;
  using size_type = std::size_t;

  class listener_id {
   public:
    constexpr listener_id() noexcept = default;
    METL_NODISCARD friend constexpr bool operator==(listener_id, listener_id) noexcept { return true; }
    METL_NODISCARD friend constexpr bool operator!=(listener_id, listener_id) noexcept { return false; }
  };

  constexpr event_dispatcher() noexcept = default;
  event_dispatcher(const event_dispatcher&) = delete;
  event_dispatcher& operator=(const event_dispatcher&) = delete;
  event_dispatcher(event_dispatcher&&) = delete;
  event_dispatcher& operator=(event_dispatcher&&) = delete;
  ~event_dispatcher() = default;

  // Always full: subscribe asserts, and gives the invalid id where the assert
  // is compiled out. The shape of the primary template's, with nothing after a
  // constant-false assert for MSVC to call unreachable (C4702).
  METL_NODISCARD listener_id subscribe(delegate_type listener) noexcept {
    const optional<listener_id> id = try_subscribe(listener);
    METL_ASSERT(id.has_value());
    return id.has_value() ? *id : listener_id{};
  }
  METL_NODISCARD optional<listener_id> try_subscribe(delegate_type listener) noexcept {
    METL_ASSERT(static_cast<bool>(listener));
    (void)listener;
    return nullopt;
  }
  bool unsubscribe(listener_id /*id*/) noexcept { return false; }
  void clear() noexcept {}
  METL_NODISCARD constexpr size_type capacity() const noexcept { return 0; }
  METL_NODISCARD size_type size() const noexcept { return 0; }
  METL_NODISCARD bool empty() const noexcept { return true; }
  void dispatch(Args... /*args*/) const {}
};

METL_DETAIL_ABI_END
}  // namespace metl
