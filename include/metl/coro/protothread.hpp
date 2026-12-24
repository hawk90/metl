#pragma once

/// @file
/// @brief Progress guarantees for `metl::coro::protothread` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | resuming at a yield point, `reset`, `is_done` | wait-free, bounded |
///   | the protothread body itself | **bounded by the body you write** |
///
/// A resume is a `switch` on the saved line number. The `__LINE__` case labels
/// are sparse, so compilers typically emit a compare tree rather than a jump
/// table: re-entering costs O(log n) comparisons in the number of yield points,
/// bounded by that count and independent of how often the thread has run. What
/// runs after the jump is your code, and this header cannot bound it. A
/// protothread that loops without yielding blocks its scheduler for as long as
/// the loop runs; the yield macros exist so that it does not have to.

// Stackless cooperative thread, modeled after Adam Dunkels' Protothreads
// (https://dunkels.com/adam/pt/). Uses Duff's-device style yield via a
// `switch` over `__LINE__` markers. State is a single `int` (`pt_line_`):
//
//     0   = initial / start
//    -1   = finished
//   else  = `__LINE__` where the thread suspended
//
// Convention:
//   - Derive from `metl::coro::protothread`.
//   - Implement `bool run() noexcept`.
//   - Inside `run()`, wrap the body with `METL_PT_BEGIN()` / `METL_PT_END()`.
//   - `run()` returns `false` on yield (still running) and `true` on completion.
//
// Limitation (inherited from the Protothreads design):
//   - Yield macros expand to `case __LINE__:` labels. Therefore no two yield
//     sites may appear on the same source line. Put each yield on its own line.
//   - Locals are not preserved across yields: store state in class members.
//   - No yield inside a `switch` of your own. The `case __LINE__:` label then
//     belongs to that inner switch, and the outer one cannot jump back to it.
//     Resuming there reaches METL_PT_BEGIN's `default:`, which aborts through
//     METL_HARDEN rather than reporting the task done with its body skipped.
//
// All operations are noexcept; the type has no virtuals, no allocations, and
// is freestanding-safe.

#include "metl/compiler.hpp"
#include "metl/config.hpp"

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace coro {

/// @brief Stackless cooperative task (C++17, no `<coroutine>`).
///
/// A Duff's-device style protothread whose suspend/resume state is a single
/// `int` (`pt_line_`). Derive from this, implement `bool run() noexcept`, and
/// wrap the body in `METL_PT_BEGIN()` / `METL_PT_END()`. `run()` returns false
/// on yield (still running) and true on completion. Runs on a single-threaded
/// cooperative loop; the body must be non-blocking.
/// @note Locals are not preserved across yields — store state in members. No two
///       yield sites may share a source line (each expands to a `case` label),
///       and no yield may sit inside a `switch` of your own (resuming there
///       aborts).
class protothread {
 public:
  protothread() noexcept = default;
  protothread(const protothread&) = delete;
  protothread& operator=(const protothread&) = delete;
  // Not movable either (#319): the scheduler holds this address, and a moved task
  // would leave it dangling and resume twice from the same line.
  protothread(protothread&&) = delete;
  protothread& operator=(protothread&&) = delete;
  ~protothread() = default;

  /// @brief Whether the task has finished. @return true once the body ran to end.
  METL_NODISCARD bool is_done() const noexcept { return pt_line_ < 0; }
  /// @brief Restart the task from the beginning on the next `run()`.
  /// @note Not from inside `run()`: the next yield overwrites it. Use
  ///       `METL_PT_RESTART()` there.
  void reset() noexcept { pt_line_ = 0; }

 protected:
  /// @brief Resume point: 0 = start, -1 = finished, else the yield's `__LINE__`.
  int pt_line_ = 0;
};

}  // namespace coro
METL_DETAIL_ABI_END
}  // namespace metl

// ---------------------------------------------------------------------------
// Protothread macros.
//
// These must be used inside a member function (conventionally `bool run()`) of
// a class derived from `metl::coro::protothread`. They read and mutate
// `this->pt_line_`. The enclosing function must return `bool`.
// ---------------------------------------------------------------------------

/// @brief Open a protothread body: dispatches to the last suspend point.
///        Must pair with `METL_PT_END()` and be used inside `bool run()`.
#define METL_PT_BEGIN()                                                         \
  switch (this->pt_line_) {                                                     \
    default:                                                                    \
      /* A finished task (-1) run again stays finished. Any other value is a */ \
      /* resume point this switch cannot reach: a yield inside a nested     */  \
      /* switch. Skipping to the end would report the task done.            */  \
      METL_HARDEN(this->pt_line_ < 0);                                          \
      this->pt_line_ = -1;                                                      \
      return true;                                                              \
    case 0:

/// @brief Suspend the task, returning control to the caller; resumes here next
///        `run()`. Each yield must be on its own source line.
#define METL_PT_YIELD()        \
  do {                         \
    this->pt_line_ = __LINE__; \
    return false;              \
    case __LINE__:;            \
  } while (0)

/// @brief Continue at once if `cond` is true; otherwise suspend, and test it again
///        on each `run()`.
/// @note It does not yield when `cond` already holds. A loop that may find it true
///       every time needs a `METL_PT_YIELD()` too.
#define METL_PT_WAIT_UNTIL(cond) \
  do {                           \
    this->pt_line_ = __LINE__;   \
    [[fallthrough]];             \
    case __LINE__:               \
      if (!(cond)) {             \
        return false;            \
      }                          \
  } while (0)

/// @brief `METL_PT_WAIT_UNTIL` with the condition negated: waits while `cond` is true.
#define METL_PT_WAIT_WHILE(cond) METL_PT_WAIT_UNTIL(!(cond))

/// @brief Restart the body from the beginning and yield (keeps the task running).
#define METL_PT_RESTART() \
  do {                    \
    this->pt_line_ = 0;   \
    return false;         \
  } while (0)

/// @brief Terminate the task early, marking it done (`run()` returns true).
#define METL_PT_EXIT()   \
  do {                   \
    this->pt_line_ = -1; \
    return true;         \
  } while (0)

/// @brief Close a protothread body: marks the task done and returns true.
#define METL_PT_END()  \
  }                    \
  this->pt_line_ = -1; \
  return true
