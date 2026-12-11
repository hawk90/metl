#include "metl_check.hpp"

#include <functional>
#include <type_traits>
#include <utility>

#include <metl/optional.hpp>

namespace {

struct tracker {
  static int constructions;
  static int destructions;

  tracker() : value(0) { ++constructions; }
  explicit tracker(int input) : value(input) { ++constructions; }
  tracker(int a, int b) : value(a + b) { ++constructions; }
  tracker(const tracker& other) : value(other.value) { ++constructions; }
  tracker(tracker&& other) noexcept : value(other.value) { ++constructions; }

  tracker& operator=(const tracker& other) {
    value = other.value;
    return *this;
  }

  tracker& operator=(tracker&& other) noexcept {
    value = other.value;
    return *this;
  }

  ~tracker() { ++destructions; }

  int value;
};

int tracker::constructions = 0;
int tracker::destructions = 0;

}  // namespace

// #561: the converting constructor is explicit exactly when the conversion is,
// as for std::optional.
namespace {
struct explicit_from_int {
  int value;
  explicit explicit_from_int(int v) : value(v) {}
};
static_assert(!std::is_convertible_v<int, metl::optional<explicit_from_int>>);
static_assert(std::is_constructible_v<metl::optional<explicit_from_int>, int>);
static_assert(std::is_convertible_v<int, metl::optional<long>>);
static_assert(std::is_convertible_v<const char*, metl::optional<const char*>>);
static_assert(std::is_convertible_v<tracker, metl::optional<tracker>>);
static_assert(!std::is_convertible_v<int, metl::optional<tracker>>);
}  // namespace

// #316: C++20 three-way comparison, so a struct that defaults its own <=>
// can hold one of these.
#if METL_DETAIL_HAS_THREE_WAY
#include <compare>
// clang-format off
namespace {
struct cmp_record {
  int id;
  metl::optional<int> field;
  auto operator<=>(const cmp_record&) const = default;
};
void three_way_comparison() {
  const cmp_record empty{1, metl::nullopt};
  const cmp_record five{1, 5};
  CHECK(empty < five);
  CHECK(std::is_eq(five <=> five));
  CHECK(std::is_lt(metl::optional<int>(3) <=> metl::optional<int>(4)));
  CHECK(std::is_eq(metl::optional<int>() <=> metl::nullopt));
  CHECK(std::is_gt(metl::optional<int>(0) <=> metl::nullopt));
}
}  // namespace
// clang-format on
#define METL_TEST_THREE_WAY 1
#endif

// #561 (LWG 3886): the converting constructor's U defaults to remove_cv_t<T>,
// so a braced list for an optional<const T> builds a T and moves it in.
namespace {
struct copy_move_count {
  int copies = 0;
  int moves = 0;
  copy_move_count(int, int) {}
  copy_move_count(const copy_move_count& other) : copies(other.copies + 1), moves(other.moves) {}
  copy_move_count(copy_move_count&& other) noexcept : copies(other.copies), moves(other.moves + 1) {}
  copy_move_count& operator=(const copy_move_count&) = delete;
  copy_move_count& operator=(copy_move_count&&) = delete;
  ~copy_move_count() = default;
};
}  // namespace

int main() {
  {
    const metl::optional<const copy_move_count> braced({1, 2});
    CHECK(braced.has_value() && braced->copies == 0 && braced->moves == 1);
  }
  // The explicit converting constructor still constructs (#561).
  {
    const metl::optional<explicit_from_int> o(7);
    CHECK(o.has_value() && o->value == 7);
  }
#ifdef METL_TEST_THREE_WAY
  three_way_comparison();
#endif
  metl::optional<int> empty;
  CHECK(!empty.has_value());

  empty = 7;
  CHECK(empty.has_value());
  CHECK_EQ(*empty, 7);

  metl::optional<int> copied(empty);
  CHECK(copied.has_value());
  CHECK_EQ(copied.value(), 7);

  copied.emplace(11);
  CHECK_EQ(copied.value_or(0), 11);

  copied.reset();
  CHECK_EQ(copied.value_or(9), 9);

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::optional<tracker> item;
    item.emplace(42);
    CHECK(item.has_value());
    CHECK_EQ(item->value, 42);

    metl::optional<tracker> moved(static_cast<metl::optional<tracker>&&>(item));
    CHECK(moved.has_value());
    CHECK_EQ(moved->value, 42);

    moved = metl::nullopt;
    CHECK(!moved.has_value());
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);

  // ---- in_place_t constructor --------------------------------------------
  {
    metl::optional<tracker> in_place(metl::in_place, 3, 4);
    CHECK(in_place.has_value());
    CHECK_EQ(in_place->value, 7);
  }

  // ---- make_optional ------------------------------------------------------
  {
    auto a = metl::make_optional(42);
    CHECK(a.has_value());
    CHECK_EQ(*a, 42);
    auto b = metl::make_optional<tracker>(1, 2);
    CHECK(b.has_value());
    CHECK_EQ(b->value, 3);
  }

  // ---- optional<optional<T>> hijack prevention ---------------------------
  {
    metl::optional<int> inner(5);
    metl::optional<metl::optional<int>> outer(inner);
    CHECK(outer.has_value());
    CHECK((*outer).has_value());
    CHECK_EQ(**outer, 5);

    // outer empty initially
    metl::optional<metl::optional<int>> outer2;
    CHECK(!outer2.has_value());
  }

  // ---- swap ---------------------------------------------------------------
  {
    metl::optional<int> a(1);
    metl::optional<int> b(2);
    a.swap(b);
    CHECK_EQ(*a, 2);
    CHECK_EQ(*b, 1);

    metl::optional<int> c;
    metl::optional<int> d(99);
    c.swap(d);
    CHECK(c.has_value());
    CHECK_EQ(*c, 99);
    CHECK(!d.has_value());

    using metl::swap;
    swap(c, d);
    CHECK(!c.has_value());
    CHECK(d.has_value());
    CHECK_EQ(*d, 99);
  }

  // ---- rvalue observers: the reference names the stored value -------------
  {
    metl::optional<int> a(5);
    int&& moved = *static_cast<metl::optional<int>&&>(a);
    moved = 6;
    CHECK_EQ(*a, 6);

    const metl::optional<int> ca(7);
    const int&& via_star = *static_cast<const metl::optional<int>&&>(ca);
    const int&& via_value = static_cast<const metl::optional<int>&&>(ca).value();
    CHECK(&via_star == &*ca);
    CHECK(&via_value == &*ca);
    CHECK_EQ(via_value, 7);
  }

  // ---- comparisons: optional vs optional ---------------------------------
  {
    metl::optional<int> a(1);
    metl::optional<int> b(1);
    metl::optional<int> c(2);
    metl::optional<int> e;
    metl::optional<int> f;

    CHECK(a == b);
    CHECK(!(a != b));
    CHECK(a < c);
    CHECK(c > a);
    CHECK(a <= b);
    CHECK(a >= b);
    CHECK(e == f);
    CHECK(e < a);  // empty < non-empty
    CHECK(!(a < e));
  }

  // ---- comparisons: optional vs nullopt ----------------------------------
  {
    metl::optional<int> a(1);
    metl::optional<int> e;

    CHECK(!(a == metl::nullopt));
    CHECK(e == metl::nullopt);
    CHECK(!(metl::nullopt == a));
    CHECK(metl::nullopt == e);
    CHECK(a != metl::nullopt);
    CHECK(!(e != metl::nullopt));
    CHECK(!(a < metl::nullopt));
    CHECK(!(metl::nullopt < e));
    CHECK(metl::nullopt < a);
  }

  // ---- comparisons: optional vs T ----------------------------------------
  {
    metl::optional<int> a(5);
    metl::optional<int> e;

    CHECK(a == 5);
    CHECK(!(a == 6));
    CHECK(5 == a);
    CHECK(!(a != 5));
    CHECK(e != 5);
    CHECK(a < 6);
    CHECK(4 < a);
    CHECK(e < 5);  // empty always < T
  }

  // ---- monadic and_then ---------------------------------------------------
  {
    auto doubler = [](int x) -> metl::optional<int> { return metl::optional<int>(x * 2); };
    metl::optional<int> a(5);
    auto r = a.and_then(doubler);
    CHECK(r.has_value());
    CHECK_EQ(*r, 10);

    metl::optional<int> e;
    auto r2 = e.and_then(doubler);
    CHECK(!r2.has_value());

    // rvalue
    auto r3 = metl::optional<int>(7).and_then(doubler);
    CHECK(r3.has_value());
    CHECK_EQ(*r3, 14);

    // const&
    const metl::optional<int> ca(3);
    auto r4 = ca.and_then(doubler);
    CHECK(r4.has_value());
    CHECK_EQ(*r4, 6);

    // and_then may change the contained value type (still a metl::optional).
    auto to_long = [](int x) -> metl::optional<long> { return metl::optional<long>(x + 100L); };
    auto r5 = metl::optional<int>(1).and_then(to_long);
    CHECK(r5.has_value());
    CHECK_EQ(*r5, 101L);
  }

  // ---- monadic transform --------------------------------------------------
  {
    auto add_one = [](int x) { return x + 1; };
    metl::optional<int> a(10);
    auto r = a.transform(add_one);
    CHECK(r.has_value());
    CHECK_EQ(*r, 11);

    metl::optional<int> e;
    auto r2 = e.transform(add_one);
    CHECK(!r2.has_value());

    // rvalue
    auto r3 = metl::optional<int>(20).transform(add_one);
    CHECK(r3.has_value());
    CHECK_EQ(*r3, 21);

    // const&
    const metl::optional<int> ca(5);
    auto r4 = ca.transform(add_one);
    CHECK(r4.has_value());
    CHECK_EQ(*r4, 6);
  }

  // ---- monadic or_else ----------------------------------------------------
  {
    auto fallback = []() -> metl::optional<int> { return metl::optional<int>(99); };
    metl::optional<int> e;
    auto r = static_cast<metl::optional<int>&&>(e).or_else(fallback);
    CHECK(r.has_value());
    CHECK_EQ(*r, 99);

    metl::optional<int> a(7);
    auto r2 = static_cast<metl::optional<int>&&>(a).or_else(fallback);
    CHECK(r2.has_value());
    CHECK_EQ(*r2, 7);

    const metl::optional<int> ce;
    auto r3 = ce.or_else(fallback);
    CHECK(r3.has_value());
    CHECK_EQ(*r3, 99);

    const metl::optional<int> ca(5);
    auto r4 = ca.or_else(fallback);
    CHECK(r4.has_value());
    CHECK_EQ(*r4, 5);
  }

  // ---- std::hash specialization ------------------------------------------
  {
    metl::optional<int> a(42);
    metl::optional<int> e;
    std::hash<metl::optional<int>> h;
    CHECK_EQ(h(a), std::hash<int>{}(42));
    CHECK_EQ(h(e), static_cast<std::size_t>(0));
  }

  // ---- value_or ref-qual variants ----------------------------------------
  {
    metl::optional<int> a(5);
    metl::optional<int> e;
    int v1 = a.value_or(99);
    int v2 = e.value_or(99);
    CHECK_EQ(v1, 5);
    CHECK_EQ(v2, 99);

    int v3 = static_cast<metl::optional<int>&&>(metl::optional<int>(7)).value_or(99);
    CHECK_EQ(v3, 7);

    const metl::optional<int> ca(11);
    int v4 = ca.value_or(99);
    CHECK_EQ(v4, 11);
  }

  // ---- operator= from nullopt --------------------------------------------
  {
    metl::optional<int> a(1);
    a = metl::nullopt;
    CHECK(!a.has_value());
  }

  // `o = {}` resets a scalar optional, as it does in std::optional.
  // It used to bind `{}` to `U = T` and engage the
  // optional with `T{}`.
  {
    metl::optional<int> a{5};
    a = {};
    CHECK(!a.has_value());
    a = 7;  // assigning a value still engages
    CHECK(a.has_value());
    CHECK_EQ(*a, 7);
    a = 8;  // ... and assigns when already engaged
    CHECK_EQ(*a, 8);

    int target = 0;
    metl::optional<int*> p{&target};
    p = {};
    CHECK(!p.has_value());
  }

  return metl_test::exit_code();
}
