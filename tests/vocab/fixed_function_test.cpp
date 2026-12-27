#include "metl_check.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

#include <metl/fixed_function.hpp>

namespace {

int add_one(int value) {
  return value + 1;
}

int add_one_nx(int value) noexcept {
  return value + 1;
}

struct offsetter {
  int base;

  int operator()(int value) const { return base + value; }
};

struct counter {
  static int constructions;
  static int destructions;

  counter() : delta(0) { ++constructions; }
  explicit counter(int value) : delta(value) { ++constructions; }
  counter(const counter& other) : delta(other.delta) { ++constructions; }
  counter(counter&& other) noexcept : delta(other.delta) { ++constructions; }
  ~counter() { ++destructions; }

  int operator()(int value) const { return value + delta; }

  int delta;
};

int counter::constructions = 0;
int counter::destructions = 0;

// Move-only callable: deletes copy ops, has explicit move ops. Embedded-safe
// (no heap allocation).
struct move_only_adder {
  int delta;
  bool valid;

  move_only_adder() : delta(0), valid(true) {}
  explicit move_only_adder(int value) : delta(value), valid(true) {}
  move_only_adder(const move_only_adder&) = delete;
  move_only_adder& operator=(const move_only_adder&) = delete;
  move_only_adder(move_only_adder&& other) noexcept : delta(other.delta), valid(other.valid) {
    other.valid = false;
  }
  move_only_adder& operator=(move_only_adder&& other) noexcept {
    delta = other.delta;
    valid = other.valid;
    other.valid = false;
    return *this;
  }

  int operator()(int value) const { return value + delta; }
};

// A callable the wrapper cannot hold -- over-aligned, or with a move that may
// throw -- is not a viable conversion, so traits say no and overload resolution
// picks a caller's fallback.
#if defined(_MSC_VER)
#pragma warning(disable : 4324)  // padded due to alignas: the over-alignment is the point
#endif
struct alignas(2 * alignof(std::max_align_t)) over_aligned {
  int operator()(int value) const { return value; }
};

struct throwing_move {
  throwing_move() = default;
  throwing_move(const throwing_move&) = default;
  throwing_move(throwing_move&&) noexcept(false) {}
  int operator()(int value) const noexcept { return value; }
};

template <typename Wrapper, typename Callable>
constexpr bool viable = std::is_constructible_v<Wrapper, Callable> ||
                        std::is_convertible_v<Callable, Wrapper> || std::is_assignable_v<Wrapper&, Callable>;

template <typename Callable>
constexpr bool any_viable = viable<metl::fixed_function<int(int), 64>, Callable> ||
                            viable<metl::fixed_function<int(int) noexcept, 64>, Callable> ||
                            viable<metl::fixed_any_invocable<int(int), 64>, Callable> ||
                            viable<metl::fixed_any_invocable<int(int) noexcept, 64>, Callable>;

static_assert(!any_viable<over_aligned>, "an over-aligned callable is not a viable conversion");
static_assert(!any_viable<throwing_move>, "a callable whose move may throw is not a viable conversion");
static_assert(viable<metl::fixed_function<int(int), 64>, int (*)(int)>, "the control still converts");

int registered(const metl::fixed_function<int(int), 64>& /*function*/) {
  return 1;
}
template <typename T,
          typename = std::enable_if_t<!std::is_constructible_v<metl::fixed_function<int(int), 64>, T>>>
int registered(T&&) {
  return 2;
}

}  // namespace

int main() {
  // A registration API with a fallback for what fixed_function cannot hold.
  CHECK_EQ(registered(over_aligned{}), 2);
  CHECK_EQ(registered(throwing_move{}), 2);
  CHECK_EQ(registered(&add_one), 1);

  metl::fixed_function<int(int), 16> function;
  CHECK(!function.has_value());

  function = add_one;
  if (CHECK(function)) {
    CHECK_EQ(function(3), 4);
  }

  offsetter plus_five{5};
  function = plus_five;
  CHECK_EQ(function(7), 12);

  metl::fixed_function<int(int), 16> copied(function);
  if (CHECK(copied)) {
    CHECK_EQ(copied(2), 7);
  }

  metl::fixed_function<int(int), 16> moved(static_cast<metl::fixed_function<int(int), 16>&&>(copied));
  if (CHECK(moved)) {
    CHECK_EQ(moved(4), 9);
  }

  counter::constructions = 0;
  counter::destructions = 0;

  {
    metl::fixed_function<int(int), 16> tracked;
    tracked.assign(counter(9));
    CHECK_EQ(tracked(1), 10);

    tracked.reset();
    CHECK(!tracked.has_value());
  }

  CHECK_EQ(counter::constructions, counter::destructions);

  struct too_large {
    char payload[64];
    int operator()(int value) const { return value; }
  };

  // An oversized callable is a compile error (#164); fits<> answers the question.
  static_assert(!metl::fixed_function<int(int), 16>::fits<too_large>);
  static_assert(metl::fixed_function<int(int), 64>::fits<too_large>);
  // The constructors and operator= say so to traits and overload resolution,
  // so generic code can pick another path instead of a hard error.
  static_assert(!std::is_constructible_v<metl::fixed_function<int(int), 16>, too_large>);
  static_assert(!std::is_convertible_v<too_large, metl::fixed_function<int(int), 16>>);
  static_assert(!std::is_assignable_v<metl::fixed_function<int(int), 16>&, too_large>);
  static_assert(std::is_constructible_v<metl::fixed_function<int(int), 64>, too_large>);
  static_assert(std::is_assignable_v<metl::fixed_function<int(int), 64>&, too_large>);

  // ---- nullptr comparison --------------------------------------------------
  metl::fixed_function<int(int), 16> empty;
  CHECK(empty == nullptr);
  CHECK(!(empty != nullptr));
  CHECK(nullptr == empty);
  empty = add_one;
  CHECK(!(empty == nullptr));
  CHECK(empty != nullptr);
  empty = nullptr;
  CHECK(!(empty != nullptr));

  // ---- swap (member and free) ----------------------------------------------
  {
    metl::fixed_function<int(int), 16> a;
    metl::fixed_function<int(int), 16> b;
    a = offsetter{10};
    b = offsetter{20};
    a.swap(b);
    CHECK_EQ(a(1), 21);
    CHECK_EQ(b(1), 11);
    using std::swap;
    swap(a, b);
    CHECK_EQ(a(1), 11);
    CHECK_EQ(b(1), 21);
    // swap empty <-> filled
    metl::fixed_function<int(int), 16> c;
    metl::fixed_function<int(int), 16> d;
    d = offsetter{7};
    swap(c, d);
    if (CHECK(c)) {
      CHECK_EQ(c(0), 7);
    }
    CHECK(!d);
  }

  // ---- noexcept signature specialization -----------------------------------
  {
    metl::fixed_function<int(int) noexcept, 16> nx;
    CHECK(!nx);
    nx = add_one_nx;
    if (CHECK(nx)) {
      CHECK_EQ(nx(5), 6);
    }

    // A C++ lambda with noexcept call operator must be acceptable.
    auto nx_lambda = [](int v) noexcept -> int { return v * 2; };
    nx = nx_lambda;
    CHECK_EQ(nx(4), 8);

    // Copy/move/nullptr behaviour for the noexcept variant.
    metl::fixed_function<int(int) noexcept, 16> nx_copy(nx);
    CHECK_EQ(nx_copy(3), 6);
    nx_copy = nullptr;
    CHECK(!(nx_copy != nullptr));
    metl::fixed_function<int(int) noexcept, 16> nx_moved(std::move(nx));
    if (CHECK(nx_moved)) {
      CHECK_EQ(nx_moved(3), 6);
    }
    CHECK(!nx);
  }

  // ---- fixed_any_invocable: move-only callable -----------------------------
  {
    metl::fixed_any_invocable<int(int), 32> any;
    CHECK(!any);

    any = move_only_adder{11};
    if (CHECK(any)) {
      CHECK_EQ(any(5), 16);
    }

    // From a function pointer: the pointer overload of assign.
    metl::fixed_any_invocable<int(int), 32> any_fn(&add_one);
    if (CHECK(any_fn)) {
      CHECK_EQ(any_fn(1), 2);
    }

    // Move construction.
    metl::fixed_any_invocable<int(int), 32> any_moved(std::move(any));
    if (CHECK(any_moved)) {
      CHECK_EQ(any_moved(1), 12);
    }
    // moved-from should be empty
    CHECK(!any);

    // Move assignment.
    metl::fixed_any_invocable<int(int), 32> any_target;
    any_target = std::move(any_moved);
    if (CHECK(any_target)) {
      CHECK_EQ(any_target(0), 11);
    }

    // nullptr comparison
    CHECK(!(any_target == nullptr));
    any_target = nullptr;
    CHECK(!(any_target != nullptr));

    // assign with a move-only callable.
    metl::fixed_any_invocable<int(int), 32> any_assigned;
    any_assigned.assign(move_only_adder{3});
    CHECK_EQ(any_assigned(4), 7);

    // A too-large callable does not fit, at compile time.
    struct big_move_only {
      char pad[64];
      int extra;

      big_move_only() : extra(0) {}
      big_move_only(const big_move_only&) = delete;
      big_move_only& operator=(const big_move_only&) = delete;
      big_move_only(big_move_only&&) noexcept = default;
      big_move_only& operator=(big_move_only&&) noexcept = default;

      int operator()(int v) const { return v; }
    };
    static_assert(!metl::fixed_any_invocable<int(int), 16>::fits<big_move_only>);
    static_assert(!std::is_constructible_v<metl::fixed_any_invocable<int(int), 16>, big_move_only>);
    static_assert(!std::is_assignable_v<metl::fixed_any_invocable<int(int), 16>&, big_move_only>);
  }

  // ---- fixed_any_invocable: noexcept signature -----------------------------
  {
    metl::fixed_any_invocable<int(int) noexcept, 32> any_nx;
    auto nx_lambda = [](int v) noexcept -> int { return v + 100; };
    any_nx = nx_lambda;
    CHECK_EQ(any_nx(1), 101);

    // Move-only noexcept callable
    struct mo_nx {
      int v;
      explicit mo_nx(int value) : v(value) {}
      mo_nx(const mo_nx&) = delete;
      mo_nx& operator=(const mo_nx&) = delete;
      mo_nx(mo_nx&&) noexcept = default;
      mo_nx& operator=(mo_nx&&) noexcept = default;
      int operator()(int x) const noexcept { return x + v; }
    };
    metl::fixed_any_invocable<int(int) noexcept, 32> any_nx_mo;
    any_nx_mo = mo_nx{50};
    CHECK_EQ(any_nx_mo(2), 52);

    // From a noexcept function pointer: the pointer overload of assign.
    metl::fixed_any_invocable<int(int) noexcept, 32> any_nx_fn(&add_one_nx);
    if (CHECK(any_nx_fn)) {
      CHECK_EQ(any_nx_fn(1), 2);
    }
  }

  // ---- fixed_any_invocable: swap -------------------------------------------
  {
    metl::fixed_any_invocable<int(int), 32> a;
    metl::fixed_any_invocable<int(int), 32> b;
    a = move_only_adder{1};
    b = move_only_adder{2};
    a.swap(b);
    CHECK_EQ(a(0), 2);
    CHECK_EQ(b(0), 1);
    using std::swap;
    swap(a, b);
    CHECK_EQ(a(0), 1);
    CHECK_EQ(b(0), 2);
  }

  return metl_test::exit_code();
}
