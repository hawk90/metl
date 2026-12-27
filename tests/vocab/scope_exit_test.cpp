#include "metl_check.hpp"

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

void move_copies_a_throwing_move() {
  int runs = 0;
  {
    metl::scope_exit<copy_cleanup> source(copy_cleanup(&runs, 5));
    copy_cleanup::copies = 0;
    copy_cleanup::moves = 0;
    metl::scope_exit<copy_cleanup> target(std::move(source));
    CHECK_EQ(copy_cleanup::copies, 1);
    CHECK_EQ(copy_cleanup::moves, 0);
    CHECK(!source.active());
    CHECK(target.active());
  }
  CHECK_EQ(runs, 5);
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
    CHECK(threw);
    CHECK(source.active());
  }
  CHECK_EQ(runs, 7);
#else
  runs = 7;
#endif
  CHECK(guard_movable<move_only_nothrow>);
  CHECK(guard_nothrow_movable<move_only_nothrow>);
  CHECK(!guard_movable<move_only_throwing>);
  CHECK(guard_movable<copy_cleanup>);
  CHECK(!guard_nothrow_movable<copy_cleanup>);
  // A released guard stays released when moved.
  {
    auto released = metl::make_scope_exit([&runs]() noexcept { ++runs; });
    released.release();
    auto moved = std::move(released);
    CHECK(!moved.active());
  }
  CHECK_EQ(runs, 7);
}

}  // namespace

int main() {
  g_cleanup_count = 0;

  // Basic guard fires on scope exit.
  {
    auto guard = metl::make_scope_exit([]() noexcept { ++g_cleanup_count; });
    (void)guard;
  }
  CHECK_EQ(g_cleanup_count, 1);

  // release() disarms the guard.
  {
    auto guard = metl::make_scope_exit([]() noexcept { ++g_cleanup_count; });
    guard.release();
    CHECK(!guard.active());
  }
  CHECK_EQ(g_cleanup_count, 1);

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
  CHECK_EQ(g_cleanup_count, 2);
  g_cleanup_count = 1;

  // CTAD deduction works on a stack-built guard with function pointer.
  {
    metl::scope_exit guard(&increment_cleanup);
    (void)guard;
  }
  CHECK_EQ(g_cleanup_count, 2);

  // Move transfers ownership; only one fires.
  {
    auto guard_a = metl::make_scope_exit([]() noexcept { ++g_cleanup_count; });
    auto guard_b = static_cast<decltype(guard_a)&&>(guard_a);
    CHECK(!guard_a.active());
    CHECK(guard_b.active());
  }
  CHECK_EQ(g_cleanup_count, 3);

  // Macro form fires exactly once when the scope exits.
  {
    int local = 0;
    METL_SCOPE_EXIT(local = 42);
    CHECK_EQ(local, 0);
    METL_SCOPE_EXIT(++g_cleanup_count);
  }
  CHECK_EQ(g_cleanup_count, 4);

  // Two macros in same scope should both fire (each named after its own line, __LINE__).
  {
    METL_SCOPE_EXIT(++g_cleanup_count);
    METL_SCOPE_EXIT(++g_cleanup_count);
  }
  CHECK_EQ(g_cleanup_count, 6);

  move_copies_a_throwing_move();

  return metl_test::exit_code();
}
