#pragma once

#include "metl/attributes.hpp"
#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/destroy_layer.hpp"
#include "metl/detail/index_distance.hpp"
#include "metl/optimization.hpp"
#include "metl/type_traits.hpp"

#include <atomic>
#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

// The two points where another producer can finish a whole operation inside this
// one, which is the only repeatable way to reach the retry branches (a weak
// compare-exchange may also fail spuriously): after the ticket is read and
// before the slot's sequence is, and between the sequence and the claim
// (`_claim`). The same two for a consumer. Empty, so it adds no code.
// tests/sync/mpmc_queue_retry_test.cpp defines it before including this header,
// to run that operation there and reach every retry on every run (#622). An
// internal test seam, not configuration.
#ifndef METL_DETAIL_MPMC_RACE_POINT
#define METL_DETAIL_MPMC_RACE_POINT(side) static_cast<void>(0)
#endif

namespace metl {
METL_DETAIL_ABI_BEGIN

METL_CACHELINE_PADDED_BEGIN
namespace detail {

// The members of a mpmc_queue: their own class so that the queue's destructor
// can be trivial (detail/destroy_layer.hpp).
template <typename T, std::size_t Capacity>
class mpmc_state {
  using size_type = std::size_t;

 public:
  mpmc_state() noexcept : enqueue_pos_(0), dequeue_pos_(0) {
    // Slot i starts "ready for the producer whose ticket is i".
    for (size_type i = 0; i < Capacity; ++i) {
      cells_[i].sequence.store(i, std::memory_order_relaxed);
    }
  }
  ~mpmc_state() = default;
  mpmc_state(const mpmc_state&) = delete;
  mpmc_state& operator=(const mpmc_state&) = delete;
  mpmc_state(mpmc_state&&) = delete;
  mpmc_state& operator=(mpmc_state&&) = delete;

  // For the destructor only.
  void clear() noexcept {
    // Single-threaded at destruction: every ticket between the two counters was
    // claimed and constructed before its slot was published, so this range is
    // exactly the live elements.
    size_type pos = dequeue_pos_.load(std::memory_order_relaxed);
    const size_type end = enqueue_pos_.load(std::memory_order_relaxed);
    while (pos != end) {
      cells_[pos & mask].storage.ptr()->~T();
      ++pos;
    }
  }

 protected:
  static constexpr size_type mask = Capacity - 1;

  // The sequence number shares a line with the slot it describes on purpose: a
  // producer that claims a slot touches both, so splitting them would double the
  // coherence traffic per operation.
  struct cell {
    std::atomic<size_type> sequence;
    storage_for<T> storage;
  };

  // Producer and consumer tickets get their own lines; the two sides contend
  // heavily on their own counter and not at all on the other's.
  // The cells take the stricter alignment: alignas may not ask for less than T needs.
  alignas(alignof(cell) > METL_CACHELINE_SIZE ? alignof(cell) : METL_CACHELINE_SIZE) cell cells_[Capacity];
  METL_CACHELINE_ALIGNED std::atomic<size_type> enqueue_pos_;
  METL_CACHELINE_ALIGNED std::atomic<size_type> dequeue_pos_;
};

}  // namespace detail
METL_CACHELINE_PADDED_END

/// @brief Bounded lock-free queue for multiple producers and multiple consumers.
///
/// Fixed capacity, inline storage, no heap. Uses the sequence-number scheme
/// (Vyukov's bounded MPMC queue): every slot carries a counter that says whose
/// turn it is, so a producer and a consumer can tell "this slot is ready for me"
/// from "someone else got there first" without ever needing a double-width CAS
/// and without an ABA window — the sequence numbers only ever move forward.
///
/// **Tier 1 — capability-gated.** Needs a lock-free compare-exchange on
/// `std::size_t`. ARMv7-M and up have `LDREX`/`STREX`; **ARMv6-M (Cortex-M0/M0+)
/// does not**, and the `static_assert` below fires there rather than silently
/// degrading to a lock. On such a target, or on any single-core target where a
/// lock-free retry loop is the wrong tool, use
/// `guarded<fixed_queue<T, N>, irq_lock>` instead — masking interrupts
/// is the correct lock between an ISR and the main loop, and a lock-free retry
/// loop is not. On one core the ISR's operation completes, but the main loop's
/// compare-exchange retry fails every time an interrupt lands inside it (exception
/// entry and return clear the exclusive monitor), so its progress is bounded only
/// by the interrupt rate. And an ISR `try_pop` that preempts a producer between
/// claiming a slot and publishing it finds that slot unpublished and returns
/// false: the queue appears empty to the ISR until the main loop resumes.
///
/// Progress guarantees:
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `try_push` / `try_emplace` | **lock-free**, not wait-free -- except behind a stalled consumer |
///   | `try_pop` | **lock-free**, not wait-free -- except behind a stalled producer (below) |
///   | `size_approx` / `empty` / `full` | wait-free, bounded (and only a hint) |
///
/// Lock-free means system-wide progress, not per-thread: a thread can lose the
/// compare-exchange arbitrarily many times if others keep winning. Under
/// docs/SCOPE.md §1 that restricts this type to **multi-core use** — never
/// between an ISR and the main loop on a single core.
///
/// @par Reference invalidation
/// The queue hands out no reference to an element: `try_pop` moves the element
/// out into the caller's object.
///
/// @tparam T Element type; must be nothrow move-constructible/assignable and
///         nothrow destructible, for the same reason `spsc_queue` requires it.
/// @tparam Capacity Number of slots; must be a power of two and at least 2.
///
/// @note `try_pop` returning false does NOT mean the queue was empty. It means
///       the slot at the next dequeue ticket was not published yet -- which is
///       also what a producer that has claimed that slot and not finished
///       writing it looks like, even with later slots full. A producer stalled
///       there (preempted, or halted in a debugger) makes every `try_pop` fail
///       until it resumes: `size_approx()` can read 2 while `try_pop` keeps
///       returning false. This is the known limit of this bounded MPMC design;
///       consumers are lock-free only while producers keep running.
///       `try_push` returning false likewise means the next slot was not yet
///       released, which a full queue and a stalled consumer both produce.
///
/// **This queue does not scale with thread count — it degrades.** Every producer
/// contends on one enqueue counter and every consumer on one dequeue counter, so
/// adding threads adds cache-line contention on a single word rather than
/// parallelism. Measured with `bench/bench_mpmc.cpp` on an arm64 host (one
/// machine, and a laptop at that — treat the direction as the signal, not the
/// absolute figures):
///
///   | Configuration        | Throughput   |
///   |----------------------|--------------|
///   | 1 producer, 1 consumer | 47 Mops/s  |
///   | 2 producers, 2 consumers | 6.8 Mops/s |
///   | 4 producers, 4 consumers | 3.5 Mops/s |
///
/// Uncontended, a push+pop round trip costs about 7.5 ns here against 5.6 ns for
/// `spsc_queue`, and two-thread `spsc_queue` throughput is roughly double the
/// 1×1 figure above.
///
/// The practical reading: **if the roles are genuinely fixed, use `spsc_queue`.**
/// Reach for this type when the producer or consumer count is not one, and size
/// the workload knowing that contention, not the queue, will be the limit.
METL_CACHELINE_PADDED_BEGIN
template <typename T, std::size_t Capacity>
class mpmc_queue
    : detail::destroy_layer<detail::mpmc_state<T, Capacity>, std::is_trivially_destructible_v<T>> {
  using state_base = detail::mpmc_state<T, Capacity>;
  using state_base::cells_;
  using state_base::dequeue_pos_;
  using state_base::enqueue_pos_;
  using state_base::mask;
  using typename state_base::cell;

  static_assert(Capacity >= 2, "mpmc_queue Capacity must be at least 2");
  static_assert((Capacity & (Capacity - 1)) == 0, "mpmc_queue Capacity must be a power of two");

  // detail::dependent_true_v<T> makes the condition depend on T, so it is
  // checked when a queue is instantiated, not when the header is included:
  // GCC 12 and Clang 16 and older evaluate a non-dependent static_assert in a
  // class template at its definition, so including metl.hpp on ARMv6-M would
  // fail.
  static_assert(detail::dependent_true_v<T> && std::atomic<std::size_t>::is_always_lock_free,
                "metl::mpmc_queue requires a lock-free compare-exchange on std::size_t. "
                "ARMv6-M (Cortex-M0/M0+) has no CAS instruction. Use "
                "metl::guarded<metl::fixed_queue<T, N>, metl::irq_lock> there — and "
                "on any single-core target, where each interrupt that lands inside the retry loop "
                "costs it another attempt, without a bound.");

  static_assert(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T> &&
                    std::is_nothrow_destructible_v<T>,
                "metl::mpmc_queue requires T to be nothrow move-constructible, nothrow "
                "move-assignable and nothrow destructible");

 public:
  using value_type = T;
  using size_type = std::size_t;

  /// @note Not constexpr, unlike `spsc_queue`: each slot starts at its own
  ///       sequence number, and writing those at compile time costs either code
  ///       and a .data image proportional to `Capacity`, or an extra operation on
  ///       every push and pop. A namespace-scope queue is therefore initialized at
  ///       run time, in link order: construct it before enabling any interrupt
  ///       that uses it, or share `spsc_queue` with the ISR instead. At
  ///       `METL_HARDENING_DEBUG`, a push or pop on a queue whose constructor has
  ///       not run yet stops at `METL_DASSERT` (Capacity > 2; #290).
  // Not `= default`: value-initialization would then zero the whole buffer.
  // NOLINTNEXTLINE(modernize-use-equals-default,hicpp-use-equals-default)
  mpmc_queue() noexcept {}

  /// @note Not thread-safe: destroys whatever is left and assumes no concurrent
  ///       access, exactly like `spsc_queue`'s destructor.
  /// @note Destroys in place rather than draining through `try_pop`. Draining
  ///       would need a `T discarded;` to pop into, which would silently make
  ///       `mpmc_queue<T>` require a DEFAULT-CONSTRUCTIBLE T -- a requirement
  ///       none of the static_asserts above state, that `spsc_queue` does not
  ///       have, and that would surface only as an error inside the destructor.
  /// @note Trivial when `T`'s destructor is (#271).
  ~mpmc_queue() = default;

  mpmc_queue(const mpmc_queue&) = delete;
  mpmc_queue& operator=(const mpmc_queue&) = delete;
  mpmc_queue(mpmc_queue&&) = delete;
  mpmc_queue& operator=(mpmc_queue&&) = delete;

  /// Constructs an element in place if a slot is available.
  /// @return true if enqueued; false if the queue appeared full.
  /// @warning With exceptions enabled and a `T` constructor from @p args that
  ///          is not `noexcept`, the element is built from @p args before a slot
  ///          is claimed, so a `false` return has already moved from them. This
  ///          is SCOPE.md R1's documented exception (#575). Without exceptions,
  ///          or with a `noexcept` constructor, a `false` return leaves @p args
  ///          untouched.
  template <typename... Args>
  METL_NODISCARD bool try_emplace(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args&&...>) {
    if constexpr (std::is_nothrow_constructible_v<T, Args&&...> || METL_NO_EXCEPTIONS) {
      // Nothing can throw between claiming the slot and publishing it, so the
      // element is built in the slot, and a full queue never touches args.
      return try_claim_and_construct(std::forward<Args>(args)...);
    } else {
      // A constructor that can throw runs BEFORE a ticket is claimed: a claimed
      // slot that is never published would stall every later consumer. The
      // move into the slot cannot throw (static_assert above). This overload is
      // therefore not noexcept: the constructor's exception propagates with no
      // ticket claimed and the queue unchanged. The price is that a full queue
      // has already moved from args (#575).
      T value(std::forward<Args>(args)...);
      return try_claim_and_construct(static_cast<T&&>(value));
    }
  }

  /// Copy-enqueues an element if a slot is available.
  /// @note `noexcept` only when `T`'s copy cannot throw; a throwing copy
  ///       propagates before any slot is claimed.
  METL_NODISCARD bool try_push(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>) {
    return try_emplace(value);
  }

  /// Move-enqueues an element if a slot is available.
  METL_NODISCARD bool try_push(T&& value) noexcept { return try_emplace(std::move(value)); }

  /// Dequeues the oldest available element into `out`.
  /// @return true if an element was dequeued; false if the queue appeared empty.
  METL_NODISCARD bool try_pop(T& out) noexcept {
    require_constructed();
    cell* target = nullptr;
    size_type pos = dequeue_pos_.load(std::memory_order_relaxed);

    for (;;) {
      target = &cells_[pos & mask];
      METL_DETAIL_MPMC_RACE_POINT(pop);
      const size_type sequence = target->sequence.load(std::memory_order_acquire);
      const int difference = detail::compare_tickets(sequence, pos + 1);

      if (difference == 0) {
        METL_DETAIL_MPMC_RACE_POINT(pop_claim);
        if (dequeue_pos_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
          break;
        }
      } else if (difference < 0) {
        // The producer has not published this slot yet: empty.
        return false;
      } else {
        pos = dequeue_pos_.load(std::memory_order_relaxed);
      }
    }

    T* element = target->storage.ptr();
    out = std::move(*element);
    element->~T();
    // Release: hands the slot back to the producer whose ticket is pos + Capacity.
    target->sequence.store(pos + Capacity, std::memory_order_release);
    return true;
  }

  /// Approximate number of queued elements; only a hint under concurrent access.
  /// @note Modular subtraction, NOT `tail > head ? ... : 0`: both counters wrap,
  ///       and their difference is meaningful across the wrap where the
  ///       comparison is not (a guarded form reads 0 for a non-empty queue once the
  ///       counters wrap, so `full()` would answer false on a full queue). The result is clamped to `[0,
  ///       Capacity]` because two relaxed loads are not a snapshot -- see `detail::clamped_index_distance`,
  ///       shared with the SPSC rings.
  METL_NODISCARD size_type size_approx() const noexcept {
    const size_type head = dequeue_pos_.load(std::memory_order_relaxed);
    const size_type tail = enqueue_pos_.load(std::memory_order_relaxed);
    return detail::clamped_index_distance(head, tail, Capacity);
  }

  /// Approximate emptiness check; only a hint under concurrent access.
  METL_NODISCARD bool empty() const noexcept { return size_approx() == 0; }

  /// Approximate fullness check; only a hint under concurrent access.
  METL_NODISCARD bool full() const noexcept { return size_approx() >= Capacity; }

  /// Fixed number of slots.
  METL_NODISCARD static constexpr size_type capacity() noexcept { return Capacity; }

 private:
  // A queue in zeroed storage whose constructor has not run (a namespace-scope
  // one, used from an interrupt enabled by an earlier constructor) has every
  // sequence 0. After construction, cell 1's sequence is always 1 or 2 modulo
  // Capacity: it starts at 1, a push leaves pos + 1 and a pop pos + Capacity,
  // with pos = 1 modulo Capacity. Capacity is a power of two, so the size_t
  // wrap keeps the residue, and for Capacity > 2 the value 0 cannot occur.
  // One relaxed load, at METL_HARDENING_DEBUG only (#290).
  void require_constructed() const noexcept {
    if constexpr (Capacity > 2) {
      METL_DASSERT(cells_[1].sequence.load(std::memory_order_relaxed) != 0);
    }
  }

  // The lock-free enqueue proper: claim a ticket, construct, publish. Only ever
  // called with arguments whose construction cannot throw, or with exceptions off.
  template <typename... Args>
  METL_NODISCARD bool try_claim_and_construct(Args&&... args) noexcept {
    require_constructed();
    cell* target = nullptr;
    size_type pos = enqueue_pos_.load(std::memory_order_relaxed);

    for (;;) {
      target = &cells_[pos & mask];
      METL_DETAIL_MPMC_RACE_POINT(push);
      const size_type sequence = target->sequence.load(std::memory_order_acquire);
      // sequence and pos both wrap and only their distance is meaningful; see
      // detail::compare_tickets for why that is not a signed subtraction.
      const int difference = detail::compare_tickets(sequence, pos);

      if (difference == 0) {
        // The slot is waiting for exactly this ticket; claim the ticket.
        METL_DETAIL_MPMC_RACE_POINT(push_claim);
        if (enqueue_pos_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
          break;
        }
        // Lost the race: `pos` was refreshed by the failed exchange, retry.
      } else if (difference < 0) {
        // The slot still holds an element a consumer has not taken: full.
        return false;
      } else {
        // Another producer already advanced past us; re-read and retry.
        pos = enqueue_pos_.load(std::memory_order_relaxed);
      }
    }

    ::new (target->storage.addr()) T(std::forward<Args>(args)...);
    // Release: publishes the element to the consumer whose ticket is pos; its
    // acquire load in try_pop expects the sequence pos + 1.
    target->sequence.store(pos + 1, std::memory_order_release);
    return true;
  }
};
METL_CACHELINE_PADDED_END

METL_DETAIL_ABI_END
}  // namespace metl
