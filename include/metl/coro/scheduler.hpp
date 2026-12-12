#pragma once

/// @file
/// @brief Progress guarantees for `metl::coro::scheduler` (docs/SCOPE.md section 1).
///
///   | Operation                    | Guarantee                                            |
///   |------------------------------|------------------------------------------------------|
///   | `attach*`, `try_attach*`     | wait-free, bounded by `Capacity` squared             |
///   | `detach`, `is_attached`      | wait-free, bounded by `Capacity`                     |
///   | `run_once`                   | bounded: O(n^2) in the n tasks attached, plus each   |
///   |                              | task's own poll cost                                 |
///   | `run_until_idle`             | bounded by its `max_rounds` argument                 |
///
/// The task table is a flat array searched linearly, so attaching, detaching and
/// lookup are `Capacity`-bounded rather than constant -- attaching searches first,
/// because a task is attached at most once. Attaching also picks an attachment
/// number no live entry uses, which is up to `2 * Capacity + 1` such searches. The
/// array is small and fixed, which is the trade this type makes for having no free
/// list to corrupt.
///
/// `run_once` visits each attached task once. Its own work is O(n^2) in the n
/// tasks attached: before polling each entry of its snapshot it searches the live
/// entries for it, since an earlier poll may have detached it, and a completed
/// entry is searched for again to remove it. Measured on Cortex-M3 under QEMU
/// (#484), a round of trivial polls costs about 70 instructions per task at 4
/// tasks and 112 at 16. The rest of its bound is the sum of the tasks' own poll
/// functions, which the scheduler cannot bound for you. A task that
/// never returns is a task that never returns. `run_until_idle` takes `max_rounds`
/// for exactly this reason: a set of tasks that keep re-arming each other would
/// otherwise spin, and SCOPE.md section 2 rejects unbounded retry.
///
/// Single-threaded: this scheduler does not synchronise.

// Fixed-capacity round-robin scheduler for `protothread` and `stepper` tasks.
//
// Storage policy: non-owning. The scheduler holds raw pointers; the caller
// keeps tasks alive for as long as they are attached.
//
// Polling policy: each `run_once()` polls every attached task exactly once
// in attachment order, except, in a round run from inside a poll, the tasks
// whose polls are still running. Tasks that report completion (their poll function
// returns `false`) are removed in place. `run_until_idle()` repeatedly calls
// `run_once()` until no task is attached or `max_rounds` is reached.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/coro/protothread.hpp"
#include "metl/coro/stepper.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/fixed_vector.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace coro {

/// @brief Type-erased poll function. @return true if the task still wants to run.
using poll_fn = bool (*)(void* task) noexcept;

}  // namespace coro

namespace detail {

// One attached task: a type-erased pointer and its poll trampoline. The
// scheduler's own record, so it is not part of the public API.
struct task_slot {
  void* task;          // Non-owning pointer to the task object.
  coro::poll_fn poll;  // Trampoline that drives one step of the task.
};

}  // namespace detail

namespace coro {

/// @brief Fixed-capacity, single-threaded cooperative round-robin scheduler.
///
/// Non-owning: holds raw task pointers; the caller keeps tasks alive while
/// attached. Each `run_once()` polls every attached task exactly once in
/// attachment order and removes completed tasks in place. A round run from
/// inside a poll leaves out every task whose poll is still running, so no task
/// is entered while it runs. This is a cooperative
/// run loop, so attached task polls must be non-blocking.
/// @tparam Capacity Maximum number of simultaneously attached tasks.
template <std::size_t Capacity>
class scheduler {
 public:
  using size_type = std::size_t;

  scheduler() noexcept = default;
  scheduler(const scheduler&) = delete;
  scheduler& operator=(const scheduler&) = delete;

  /// @brief Attach a protothread-derived task exposing `bool run() noexcept`.
  /// @param t The task; must outlive its attachment. A `run()` that is not
  ///        `noexcept` fails to compile.
  /// @pre The task is not already attached; attaching it twice aborts.
  /// @return true if attached, false if the scheduler is full.
  template <typename Protothread>
  METL_NODISCARD bool try_attach_protothread(Protothread& t) noexcept {
    static_assert(noexcept(std::declval<Protothread&>().run()),
                  "a protothread's run() must be noexcept: the scheduler calls it from a noexcept poll");
    return try_attach_impl(stored_address(t), &protothread_poll<Protothread>);
  }

  /// @brief Attach a `stepper`-derived task.
  /// @param s The task; must outlive its attachment.
  /// @pre The task is not already attached; attaching it twice aborts.
  /// @return true if attached, false if the scheduler is full.
  METL_NODISCARD bool try_attach_stepper(stepper& s) noexcept {
    return try_attach_impl(static_cast<void*>(&s), &stepper_poll);
  }

  /// @brief Generic attach for any `bool(*)(void*) noexcept` poll function.
  /// @param task Task pointer passed back to `fn`. @param fn The poll trampoline.
  /// @pre The task is not already attached; attaching it twice aborts.
  /// @pre @p fn is not null; a null one aborts at every hardening level.
  /// @return true if attached, false if the scheduler is full. Every `try_attach*`
  ///         also returns false when rounds nested inside polls (a poll calling
  ///         `run_once`) hold all `2 * Capacity + 1` attachment numbers.
  METL_NODISCARD bool try_attach(void* task, poll_fn fn) noexcept { return try_attach_impl(task, fn); }

  /// @brief `try_attach_protothread`, where "full" is a programming error.
  /// @pre The scheduler has room, as `try_attach` describes; otherwise it asserts
  ///      and aborts. Use `try_attach_protothread` where full is recoverable.
  template <typename Protothread>
  void attach_protothread(Protothread& t) noexcept {
    static_assert(noexcept(std::declval<Protothread&>().run()),
                  "a protothread's run() must be noexcept: the scheduler calls it from a noexcept poll");
    attach_checked(stored_address(t), &protothread_poll<Protothread>);
  }

  /// @brief `try_attach_stepper`, where "full" is a programming error.
  /// @pre The scheduler has room, as `try_attach` describes; otherwise it asserts
  ///      and aborts. Use `try_attach_stepper` where full is recoverable.
  void attach_stepper(stepper& s) noexcept { attach_checked(static_cast<void*>(&s), &stepper_poll); }

  /// @brief `try_attach`, where "full" is a programming error.
  /// @pre The scheduler has room, as `try_attach` describes; otherwise it asserts
  ///      and aborts. Use `try_attach` where full is recoverable.
  void attach(void* task, poll_fn fn) noexcept { attach_checked(task, fn); }

  /// @brief Detach a task (linear search, O(N)).
  /// @param task A task attached with `attach_stepper` or `attach_protothread`:
  ///        the object itself, or its `stepper` or `protothread` base. A
  ///        reference to another base class names another address, and finds
  ///        nothing. A task attached with `attach(void*, fn)` is detached with
  ///        `detach_raw`.
  /// @return true if it was attached and removed.
  /// @note Safe to call from within a task's own poll (see `run_once`).
  template <typename Task>
  bool detach(Task& task) noexcept {
    static_assert(!std::is_pointer_v<Task>, "detach takes the task, not a pointer to it: write detach(task)");
    return detach_address(task_address(task));
  }

  /// @brief Whether a task is currently attached (O(N) linear search).
  /// @param task The task, looked up as `detach` describes. @return true if attached.
  template <typename Task>
  METL_NODISCARD bool is_attached(const Task& task) const noexcept {
    static_assert(!std::is_pointer_v<Task>,
                  "is_attached takes the task, not a pointer to it: write is_attached(task)");
    return holds_address(task_address(task));
  }

  /// @brief Detach by the exact pointer given to `attach(void*, fn)` (O(N)).
  /// @note Only for tasks attached with `attach(void*, fn)`. A `T*` converts
  ///       to `void*` silently, and for a task whose `stepper` or `protothread`
  ///       base is not its first subobject it names a different address than
  ///       `attach_stepper` or `attach_protothread` stored.
  /// @return true if it was attached and removed.
  bool detach_raw(void* task) noexcept { return detach_address(task); }

  /// @brief Whether the exact pointer given to `attach(void*, fn)` is attached (O(N)).
  METL_NODISCARD bool is_attached_raw(void* task) const noexcept { return holds_address(task); }

  /// @brief Poll every attached task once in attachment order.
  /// @return The number of tasks that yielded (still want to run). Completed
  ///         tasks are removed in place. Task polls may attach/detach reentrantly.
  /// @note An entry is one attachment, not a task address or a (task, poll)
  ///       pair: a task attached during the round waits for the next one, even
  ///       when it is the same object, with the same poll function, as one
  ///       detached earlier in the round. A completed attachment is the one
  ///       removed, so a task that re-attaches itself from the poll in which it
  ///       completes stays attached.
  /// @note A poll may run `run_once` itself. That nested round leaves out the
  ///       task whose poll called it, and every task an outer round is in the
  ///       poll of, attached again or not: they are still running, and are not
  ///       counted in its result. The outer round polls them as usual.
  size_type run_once() noexcept;

  /// @brief Repeatedly `run_once()` until no task is attached or `max_rounds`
  ///        rounds have run.
  /// @note A task attached during a round, such as the next step a completing
  ///       task hands off to, is polled in a later round of the same call.
  /// @param max_rounds Upper bound on rounds, guaranteeing termination.
  /// @return The total number of rounds executed.
  size_type run_until_idle(size_type max_rounds = 1024) noexcept;

  /// @brief Number of currently attached tasks.
  METL_NODISCARD size_type size() const noexcept { return tasks_.size(); }
  /// @brief Whether no tasks are attached. @return true if empty.
  METL_NODISCARD bool empty() const noexcept { return tasks_.empty(); }
  /// @brief The maximum task capacity. @return `Capacity`.
  METL_NODISCARD static constexpr size_type capacity() noexcept { return Capacity; }

 private:
  // The address a typed attach stores, and so the one detach(task) looks for:
  // the stepper or protothread subobject, which every reference to the task
  // reaches whatever base class it names. Other types: the object itself.
  template <typename Task>
  static const void* task_address(const Task& task) noexcept {
    static_assert(one_task_base<Task>,
                  "a task derived from both stepper and protothread has no single address");
    if constexpr (std::is_base_of_v<stepper, Task>) {
      return static_cast<const void*>(detail::addressof(static_cast<const stepper&>(task)));
    } else if constexpr (reaches_protothread<Task>) {
      return static_cast<const void*>(detail::addressof(static_cast<const protothread&>(task)));
    } else {
      return static_cast<const void*>(detail::addressof(task));
    }
  }

  template <typename Task>
  static constexpr bool one_task_base =
      !(std::is_base_of_v<stepper, Task> && std::is_base_of_v<protothread, Task>);

  // A protothread base the scheduler can convert to; a private one is not, and
  // such a task is attached and looked up by its own address.
  template <typename Task>
  static constexpr bool reaches_protothread = std::is_convertible_v<const Task*, const protothread*>;

  template <typename Protothread>
  static void* stored_address(Protothread& t) noexcept {
    static_assert(one_task_base<Protothread>,
                  "a task derived from both stepper and protothread has no single address");
    if constexpr (reaches_protothread<Protothread>) {
      return static_cast<void*>(detail::addressof(static_cast<protothread&>(t)));
    } else {
      return static_cast<void*>(detail::addressof(t));
    }
  }

  bool detach_address(const void* task) noexcept {
    for (size_type i = 0; i < tasks_.size(); ++i) {
      if (tasks_[i].slot.task == task) {
        tasks_.erase(tasks_.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
      }
    }
    return false;
  }

  METL_NODISCARD bool holds_address(const void* task) const noexcept {
    for (size_type i = 0; i < tasks_.size(); ++i) {
      if (tasks_[i].slot.task == task) {
        return true;
      }
    }
    return false;
  }

  template <typename Protothread>
  static bool protothread_poll(void* p) noexcept {
    // Derived `run()` returns true when done; the scheduler wants
    // "true == still running", so invert. Reference casts: a pointer downcast
    // would test for null, and GCC warns about the branch it adds.
    if constexpr (reaches_protothread<Protothread>) {
      return !static_cast<Protothread&>(*static_cast<protothread*>(p)).run();
    } else {
      return !static_cast<Protothread*>(p)->run();
    }
  }

  static bool stepper_poll(void* p) noexcept { return static_cast<stepper*>(p)->poll(); }

  void attach_checked(void* task, poll_fn fn) noexcept {
    const bool attached = try_attach_impl(task, fn);
    METL_ASSERT(attached);
    (void)attached;
  }

  METL_NODISCARD bool try_attach_impl(void* task, poll_fn fn) noexcept {
    // A second entry for the same task outlives detach() and completion, which
    // each remove one, so the scheduler would poll an object the caller has
    // destroyed. A precondition, not "full": checked first, and never stripped.
    METL_HARDEN(!holds_address(task));
    // A null poll is stored as a live entry and called by run_once: a jump to
    // address 0, the vector table on Cortex-M (#570).
    METL_HARDEN(fn != nullptr);
    size_type attachment = 0;
    if (tasks_.full() || !try_take_attachment(attachment)) {
      return false;
    }
    return tasks_.try_push_back(entry{detail::task_slot{task, fn}, attachment});
  }

  // One attachment. The number tells attachments apart where the task address
  // and poll function cannot: a task detached and attached again, even with
  // the same poll function, is a new entry.
  struct entry {
    detail::task_slot slot;
    size_type attachment;
  };

  // A round in progress: run_once's snapshot, the task it polled last (whose
  // poll it is in, whenever a nested round looks), and the round it is nested
  // in when a poll runs another round.
  struct round_frame {
    const entry* entries;
    size_type size;
    const void* polling;
    const round_frame* outer;
  };

  // Attachment numbers cycle through [0, 2 * Capacity + 1). A number is in use
  // while an entry holds it, and while a running round's snapshot holds it:
  // run_once asks holds() about every snapshot entry, so a number reissued
  // mid-round would make it poll a detached task's stale slot. Without nested
  // rounds that is at most Capacity of each, so a free number is always among
  // the next 2 * Capacity + 1; only rounds nested inside polls can use them all,
  // and then attaching reports false, as when full.
  //
  // A counter that only wraps was not enough (#310): after 2^32 attaches on a
  // 32-bit target, a new attachment could share its number with a long-lived
  // one, and the first to complete removed the other. Cycling a small range
  // also makes the reuse happen in every test, not after 49 days of uptime.
  static constexpr size_type attachment_numbers = (2 * Capacity) + 1;

  METL_NODISCARD bool try_take_attachment(size_type& out) noexcept {
    for (size_type tries = 0; tries < attachment_numbers; ++tries) {
      const size_type candidate = next_attachment_;
      next_attachment_ = next_attachment_ + 1 == attachment_numbers ? 0 : next_attachment_ + 1;
      if (!in_use(candidate)) {
        out = candidate;
        return true;
      }
    }
    return false;
  }

  METL_NODISCARD bool in_use(size_type attachment) const noexcept {
    if (holds(attachment)) {
      return true;
    }
    for (const round_frame* frame = round_; frame != nullptr; frame = frame->outer) {
      for (size_type i = 0; i < frame->size; ++i) {
        if (frame->entries[i].attachment == attachment) {
          return true;
        }
      }
    }
    return false;
  }

  // Whether a round this one is nested in is polling `task` right now. A
  // nested round skips it: its poll has not returned, so polling it again
  // would enter it while it runs.
  METL_NODISCARD bool polled_outside(const void* task) const noexcept {
    for (const round_frame* frame = round_; frame != nullptr; frame = frame->outer) {
      if (frame->polling == task) {
        return true;
      }
    }
    return false;
  }

  // Whether the attachment is still attached.
  METL_NODISCARD bool holds(size_type attachment) const noexcept {
    for (size_type i = 0; i < tasks_.size(); ++i) {
      if (tasks_[i].attachment == attachment) {
        return true;
      }
    }
    return false;
  }

  // Removes the attachment, if still attached.
  void remove(size_type attachment) noexcept {
    for (size_type i = 0; i < tasks_.size(); ++i) {
      if (tasks_[i].attachment == attachment) {
        tasks_.erase(tasks_.begin() + static_cast<std::ptrdiff_t>(i));
        return;
      }
    }
  }

  metl::fixed_vector<entry, Capacity> tasks_;
  size_type next_attachment_ = 0;
  // The innermost running round, while run_once runs; see try_take_attachment.
  const round_frame* round_ = nullptr;
};

template <std::size_t Capacity>
typename scheduler<Capacity>::size_type scheduler<Capacity>::run_once() noexcept {
  // Reentrancy contract: a task's poll() may detach() or (try_)attach() tasks
  // — including itself — mid-round. We therefore snapshot the set of tasks
  // attached at entry and poll exactly that set, in attachment order. Iterating
  // the live vector by cached index/size is unsafe: a detach() shifts elements
  // and shrinks the vector, so a cached index would read a stale or
  // out-of-bounds slot.
  entry snapshot[Capacity == 0 ? 1 : Capacity];
  const size_type n = tasks_.size();
  for (size_type i = 0; i < n; ++i) {
    snapshot[i] = tasks_[i];
  }
  // Reserve the snapshot's numbers until the round ends.
  round_frame frame{snapshot, n, nullptr, round_};
  round_ = &frame;

  size_type still_running = 0;
  for (size_type i = 0; i < n; ++i) {
    const entry e = snapshot[i];
    // A previous poll in this round may have detached this entry, and may have
    // attached something since -- at the same address, even with the same poll
    // function. Only the snapshot's own attachment is still this entry; anything
    // else is a mid-round attachment, which waits for the next round.
    if (!holds(e.attachment)) {
      continue;
    }
    // A round run from inside a poll leaves out every task an outer round is
    // polling: it is still running. Without an outer round, polled_outside()
    // finds only this frame, whose `polling` is an earlier entry and never this
    // task: attach refuses a task twice (METL_HARDEN). So the `outer` test only
    // skips the walk, and the walk costs 3-8% more instructions per round
    // (qemu_bench_probe scheduler_run_once, #780).
    if (frame.outer != nullptr && polled_outside(e.slot.task)) {
      continue;
    }
    frame.polling = e.slot.task;
    const bool more = e.slot.poll(e.slot.task);
    if (more) {
      ++still_running;
    } else {
      // Completed: remove this attachment. Its poll may have detached it
      // already, or attached the task again; only the one that completed goes.
      remove(e.attachment);
    }
  }
  round_ = frame.outer;
  return still_running;
}

template <std::size_t Capacity>
typename scheduler<Capacity>::size_type scheduler<Capacity>::run_until_idle(size_type max_rounds) noexcept {
  // Not "until a round yields nothing": a task that completes after attaching
  // a successor makes a round that yields nothing and leaves the successor
  // attached, unpolled. Every task still attached after a round is one that
  // wants to run, so the loop ends when none is.
  size_type rounds = 0;
  while (rounds < max_rounds && size() > 0) {
    (void)run_once();
    ++rounds;
  }
  return rounds;
}

}  // namespace coro
METL_DETAIL_ABI_END
}  // namespace metl
