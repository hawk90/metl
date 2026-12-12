#include <type_traits>
#include <utility>

#include <metl/config.hpp>
#include <metl/expected.hpp>
#include <metl/scope_exit.hpp>

namespace {

int g_cleanup_count = 0;

void increment_cleanup() noexcept {
  ++g_cleanup_count;
}

// A cleanup whose move can throw and whose copy is counted. As P0052, the
// guard's move constructor copies it, so a throw leaves the source armed with
// its callable intact; `throw_on_copy` makes that copy the one that throws.
struct copy_cleanup {
  static int copies;
  static int moves;
  static bool throw_on_copy;
  int* runs;
  int token;
  copy_cleanup(int* r, int t) noexcept : runs(r), token(t) {}
  copy_cleanup(const copy_cleanup& other) : runs(other.runs), token(other.token) {
    if (throw_on_copy) {
#if !METL_NO_EXCEPTIONS
      throw 1;
#endif
    }
    ++copies;
  }
  copy_cleanup(copy_cleanup&& other) noexcept(false) : runs(other.runs), token(other.token) {
    other.token = 0;
    ++moves;
  }
  void operator()() const noexcept { *runs += token; }
};
int copy_cleanup::copies = 0;
int copy_cleanup::moves = 0;
bool copy_cleanup::throw_on_copy = false;

// Move-only, with a move that can throw: nothing safe to build a moved guard
// from, so the guard has no move constructor.
struct move_only_throwing {
  move_only_throwing() = default;
  move_only_throwing(const move_only_throwing&) = delete;
  move_only_throwing(move_only_throwing&&) noexcept(false) {}
  void operator()() const noexcept {}
};
struct move_only_nothrow {
  move_only_nothrow() = default;
  move_only_nothrow(const move_only_nothrow&) = delete;
  move_only_nothrow(move_only_nothrow&&) noexcept = default;
  void operator()() const noexcept {}
};

template <typename F>
constexpr bool guard_movable = std::is_move_constructible_v<metl::scope_exit<F>>;
template <typename F>
constexpr bool guard_nothrow_movable = std::is_nothrow_move_constructible_v<metl::scope_exit<F>>;

// Returns 0, or the failed step.
int move_copies_a_throwing_move() {
  int runs = 0;
  {
    metl::scope_exit<copy_cleanup> source(copy_cleanup(&runs, 5));
    copy_cleanup::copies = 0;
    copy_cleanup::moves = 0;
    metl::scope_exit<copy_cleanup> target(std::move(source));
    if (copy_cleanup::copies != 1 || copy_cleanup::moves != 0) {
      return 1;
    }
    if (source.active() || !target.active()) {
      return 2;
    }
  }
  if (runs != 5) {
    return 3;
  }
#if !METL_NO_EXCEPTIONS
  // The copy throws: the source keeps its callable and stays armed.
  runs = 0;
  {
    metl::scope_exit<copy_cleanup> source(copy_cleanup(&runs, 7));
    copy_cleanup::throw_on_copy = true;
    bool threw = false;
    try {
      metl::scope_exit<copy_cleanup> target(std::move(source));
    } catch (int) {
      threw = true;
    }
    copy_cleanup::throw_on_copy = false;
    if (!threw || !source.active()) {
      return 4;
    }
  }
  if (runs != 7) {
    return 5;
  }
#else
  runs = 7;
#endif
  if (!guard_movable<move_only_nothrow> || !guard_nothrow_movable<move_only_nothrow> ||
      guard_movable<move_only_throwing> || !guard_movable<copy_cleanup> ||
      guard_nothrow_movable<copy_cleanup>) {
    return 6;
  }
  // A released guard stays released when moved.
  {
    auto released = metl::make_scope_exit([&runs]() noexcept { ++runs; });
    released.release();
    auto moved = std::move(released);
    if (moved.active()) {
      return 7;
    }
  }
  if (runs != 7) {
    return 8;
  }
  return 0;
}

}  // namespace

int main() {
  g_cleanup_count = 0;

  // Basic guard fires on scope exit.
  {
    auto guard = metl::make_scope_exit([]() noexcept { ++g_cleanup_count; });
    (void)guard;
  }
  if (g_cleanup_count != 1) {
    return 1;
  }

  // release() disarms the guard.
  {
    auto guard = metl::make_scope_exit([]() noexcept { ++g_cleanup_count; });
    guard.release();
    if (guard.active()) {
      return 2;
    }
  }
  if (g_cleanup_count != 1) {
    return 3;
  }

  // A callable returning a [[nodiscard]] type (metl::expected is one) runs, and
  // its result is dropped without a warning inside the guard; this file builds
  // with -Werror.
  {
    auto guard = metl::make_scope_exit([]() noexcept -> metl::expected<int, int> {
      ++g_cleanup_count;
      return 1;
    });
    (void)guard;
  }
  if (g_cleanup_count != 2) {
    return 40;
  }
  g_cleanup_count = 1;

  // CTAD deduction works on a stack-built guard with function pointer.
  {
    metl::scope_exit guard(&increment_cleanup);
    (void)guard;
  }
  if (g_cleanup_count != 2) {
    return 4;
  }

  // Move transfers ownership; only one fires.
  {
    auto guard_a = metl::make_scope_exit([]() noexcept { ++g_cleanup_count; });
    auto guard_b = static_cast<decltype(guard_a)&&>(guard_a);
    if (guard_a.active()) {
      return 5;
    }
    if (!guard_b.active()) {
      return 6;
    }
  }
  if (g_cleanup_count != 3) {
    return 7;
  }

  // Macro form fires exactly once when the scope exits.
  {
    int local = 0;
    METL_SCOPE_EXIT(local = 42);
    if (local != 0) {
      return 8;
    }
    // The macro variable goes out of scope here, modifying local.
    METL_SCOPE_EXIT(++g_cleanup_count);
  }
  if (g_cleanup_count != 4) {
    return 9;
  }

  // Two macros in same scope should both fire (each named after its own line, __LINE__).
  {
    METL_SCOPE_EXIT(++g_cleanup_count);
    METL_SCOPE_EXIT(++g_cleanup_count);
  }
  if (g_cleanup_count != 6) {
    return 10;
  }

  if (const int step = move_copies_a_throwing_move(); step != 0) {
    return 50 + step;
  }

  return 0;
}
