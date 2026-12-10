#pragma once

/// @file
/// @brief Progress guarantees for `metl::fsm` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `dispatch` | wait-free, bounded by the transition and hook tables |
///   | `current_state` | wait-free, bounded |
///   | `can_dispatch` | wait-free, bounded by `TransitionCount` comparisons |
///
/// The transition table is scanned linearly, so a dispatch costs at most
/// `TransitionCount` comparisons plus one scan each of the exit-hook and
/// entry-hook tables. All three counts are template parameters -- fixed when the
/// machine is declared, not a function of how many events have been handled.
///
/// What this header cannot bound is the handlers: a transition action, an entry
/// hook, or an exit hook runs inside `dispatch`, and a handler that blocks blocks
/// the dispatch. If the machine drives something with a deadline, the bound lives
/// in the handlers.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/delegate.hpp"
#include "metl/detail/array_or_empty.hpp"

#include <array>
#include <cstddef>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief One transition rule: `from` state + `event` moves to `to` state,
///        optionally invoking `action(from, event, to)`.
/// @tparam State The state type. @tparam Event The event type.
template <typename State, typename Event>
struct fsm_transition {
  State from;                                  ///< Source state this rule matches.
  Event event;                                 ///< Triggering event this rule matches.
  State to;                                    ///< Destination state to commit on a match.
  delegate<void(State, Event, State)> action;  ///< Optional transition action.
};

/// @brief A per-state hook: `handler(state)` runs on entry to / exit from `state`.
/// @tparam State The state type.
template <typename State>
struct fsm_state_hook {
  State state;                    ///< State this hook is associated with.
  delegate<void(State)> handler;  ///< Callback invoked for that state.
};

/// @brief Fixed-size table-driven finite state machine (no heap, no virtuals).
///
/// Dispatch looks up a matching transition for the current state and event in a
/// linear table. On a match it runs the exit hook, commits the new state, runs
/// the transition action, then runs the entry hook. See `dispatch` for the
/// important commit-before-action ordering.
/// @tparam State The state type (comparable with `==`).
/// @tparam Event The event type (comparable with `==`).
/// @tparam TransitionCount Number of transition rules in the table.
/// @tparam EntryHookCount Number of entry hooks (default 0).
/// @tparam ExitHookCount Number of exit hooks (default 0).
template <typename State,
          typename Event,
          std::size_t TransitionCount,
          std::size_t EntryHookCount = 0,
          std::size_t ExitHookCount = 0>
class fsm {
 private:
  // Not constructible from anything: stands in for the rvalue overloads of a
  // zero-length table, which has nothing to dangle.
  template <typename T>
  class no_rvalue_table {
    struct tag {};

   public:
    explicit no_rvalue_table(tag) noexcept {}
  };
  template <typename T, std::size_t N>
  using rvalue_table = std::conditional_t<N == 0, no_rvalue_table<T>, const std::array<T, N>&&>;

 public:
  using state_type = State;
  using event_type = Event;
  using transition_type = fsm_transition<State, Event>;
  using state_hook_type = fsm_state_hook<State>;

  /// @brief Construct with an initial state and transition table (no hooks).
  /// @param initial_state The starting state.
  /// @param transitions The transition rule table. Referenced, not copied
  ///        (#164): it must outlive the machine, so it is usually a `static
  ///        const` (or `constexpr`) table that stays in flash.
  /// @note The initial state's entry hook never runs: a machine starts in it,
  ///       it does not enter it.
  constexpr fsm(State initial_state, const std::array<transition_type, TransitionCount>& transitions) noexcept
      : current_state_(initial_state),
        transitions_(transitions),
        entry_hooks_(std::array<state_hook_type, 0>{}),
        exit_hooks_(std::array<state_hook_type, 0>{}) {
    static_assert(EntryHookCount == 0 && ExitHookCount == 0,
                  "an fsm with hooks takes its hook tables in the constructor; pass them");
  }

  /// @brief Construct with an initial state, transition table, and entry/exit hooks.
  /// @param initial_state The starting state.
  /// @param transitions The transition rule table.
  /// @param entry_hooks Hooks run when a state is entered.
  /// @param exit_hooks Hooks run when a state is exited.
  /// All three tables are referenced, not copied, and must outlive the machine.
  constexpr fsm(State initial_state,
                const std::array<transition_type, TransitionCount>& transitions,
                const std::array<state_hook_type, EntryHookCount>& entry_hooks,
                const std::array<state_hook_type, ExitHookCount>& exit_hooks) noexcept
      : current_state_(initial_state),
        transitions_(transitions),
        entry_hooks_(entry_hooks),
        exit_hooks_(exit_hooks) {}

  /// Neither copyable nor movable (#319, #164). Hooks and actions are
  /// delegates, usually bound to the object that owns the machine; a copy or
  /// move of that owner would keep calling the original.
  fsm(const fsm&) = delete;
  fsm& operator=(const fsm&) = delete;
  fsm(fsm&&) = delete;
  fsm& operator=(fsm&&) = delete;
  ~fsm() = default;

  // A temporary table would dangle as soon as the constructor returns. A
  // zero-length one holds nothing, so `{}` stays fine there.
  fsm(State, rvalue_table<transition_type, TransitionCount>) = delete;
  fsm(State,
      rvalue_table<transition_type, TransitionCount>,
      const std::array<state_hook_type, EntryHookCount>&,
      const std::array<state_hook_type, ExitHookCount>&) = delete;
  fsm(State,
      const std::array<transition_type, TransitionCount>&,
      rvalue_table<state_hook_type, EntryHookCount>,
      const std::array<state_hook_type, ExitHookCount>&) = delete;
  fsm(State,
      const std::array<transition_type, TransitionCount>&,
      const std::array<state_hook_type, EntryHookCount>&,
      rvalue_table<state_hook_type, ExitHookCount>) = delete;

  /// @brief The current state. @return The state the machine is currently in.
  METL_NODISCARD constexpr State current_state() const noexcept { return current_state_; }

  /// @brief Whether a transition exists for the current state and `event`.
  /// @param event The event to test. @return true if `dispatch(event)` would fire.
  METL_NODISCARD bool can_dispatch(Event event) const noexcept {
    return find_transition(current_state_, event) != nullptr;
  }

  /// @brief Dispatch an event, running the matching transition if any.
  ///
  /// On a match: runs the exit hook for the old state, commits the new state,
  /// runs the transition action, then runs the entry hook for the new state.
  /// @param event The event to process.
  /// @return true if a transition fired, false if no rule matched (state unchanged).
  ///         Discardable, as `erase` is (SCOPE.md R4): it answers a question, it
  ///         does not report a failure.
  /// @note The new state is committed BEFORE the transition action runs, so a
  ///       reentrant `dispatch()` from within the action observes the updated
  ///       state and cannot re-fire this same transition. Such a dispatch
  ///       chains: the state it leaves was never entered, so its exit hook is
  ///       skipped, and this call's entry hook is skipped because the machine
  ///       has moved on. `a -> b` whose action dispatches `b -> c` runs
  ///       `exit a, enter c`.
  /// @note Not `noexcept`: a transition action that throws propagates out of
  ///       `dispatch`. An entry or exit hook that throws still terminates:
  ///       hooks are invoked from a `noexcept` helper. After a throwing action
  ///       the new state is already committed and has not been entered, so a
  ///       later dispatch out of it skips its exit hook.
  /// @pre Not called from an exit hook. The state being left is still current
  ///      there, so a dispatch would find the same transition and recurse
  ///      without end. Checked by `METL_ASSERT`; an entry hook or a transition
  ///      action may dispatch.
  bool dispatch(Event event) {
    METL_ASSERT(!exiting_);
    const transition_type* transition = find_transition(current_state_, event);
    if (transition == nullptr) {
      return false;
    }

    const State previous = current_state_;
    const State next = transition->to;
    if (entered_) {
      exiting_ = true;
      if constexpr (ExitHookCount > 0) {
        invoke_hook(exit_hooks_, previous);
      }
      exiting_ = false;
    }

    // Commit the state transition BEFORE running the action. If the action
    // reentrantly calls dispatch(), it must observe the new state; otherwise it
    // would still see `previous` and could re-fire this very transition.
    current_state_ = next;
    entered_ = false;

    if (transition->action) {
      transition->action(previous, event, next);
    }

    // A dispatch from the action has already entered its own target; entering
    // `next` now would run its entry hook after the machine left it.
    if (!entered_ && current_state_ == next) {
      entered_ = true;
      if constexpr (EntryHookCount > 0) {
        invoke_hook(entry_hooks_, next);
      }
    }
    return true;
  }

 private:
  template <std::size_t Count>
  static void invoke_hook(const std::array<state_hook_type, Count>& hooks, State state) noexcept {
    for (std::size_t i = 0; i < Count; ++i) {
      if (hooks[i].state == state && hooks[i].handler) {
        hooks[i].handler(state);
        return;
      }
    }
  }

  const transition_type* find_transition(State state, Event event) const noexcept {
    if constexpr (TransitionCount > 0) {
      for (std::size_t i = 0; i < TransitionCount; ++i) {
        if (transitions_[i].from == state && transitions_[i].event == event) {
          return &transitions_[i];
        }
      }
    }
    (void)state;
    (void)event;
    return nullptr;
  }

  State current_state_;
  // False between committing a state and running its entry hook, i.e. while a
  // transition action runs. A dispatch from there leaves a state that was
  // never entered, so it must not run that state's exit hook.
  bool entered_ = true;
  // True while an exit hook runs; `dispatch` asserts it is false.
  bool exiting_ = false;
  // The tables are referenced (#164): a copy put a second one in RAM next to
  // the static one in flash. A zero-length table is an empty type and holds
  // no reference (#696).
  template <typename T, std::size_t N>
  using table_ref = std::conditional_t<N == 0, detail::empty_array<T>, const std::array<T, N>&>;

  table_ref<transition_type, TransitionCount> transitions_;
  table_ref<state_hook_type, EntryHookCount> entry_hooks_;
  table_ref<state_hook_type, ExitHookCount> exit_hooks_;
};

METL_DETAIL_ABI_END
}  // namespace metl
