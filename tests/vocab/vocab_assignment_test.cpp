// Assignment semantics of optional that std users rely on.
//
//   * optional<bool> from another optional: bool is constructible from
//     optional<U> through its explicit operator bool, so the source's
//     has_value() became the stored value (an empty optional<int> gave an
//     engaged optional<bool> holding false). Refused now.
//   * optional<const T> did not compile: placement new needed a const T* as
//     void*. It constructs, and value_or drops the const. Like std::optional's,
//     it is not assignable (#561): emplace or reset replace the value.

#include "metl_check.hpp"

#include <type_traits>

#include <metl/optional.hpp>

namespace {

// --- optional<bool> ----------------------------------------------------------

static_assert(!std::is_constructible_v<metl::optional<bool>, metl::optional<int>>,
              "optional<bool> must not take an optional's has_value() as its value");
static_assert(!std::is_constructible_v<metl::optional<bool>, const metl::optional<int>&>, "");
static_assert(!std::is_assignable_v<metl::optional<bool>&, metl::optional<int>>, "");
static_assert(std::is_constructible_v<metl::optional<bool>, bool>, "a bool still converts");
static_assert(std::is_constructible_v<metl::optional<bool>, int>, "so does an int");
static_assert(std::is_constructible_v<metl::optional<int>, metl::optional<int>>, "copy is unaffected");

// --- optional<const T> -----------------------------------------------------------

struct point {
  int x;
};

void optional_of_const() {
  static_assert(!std::is_copy_assignable_v<metl::optional<const int>>, "std's rule: T must be assignable");
  static_assert(!std::is_move_assignable_v<metl::optional<const int>>, "");
  static_assert(!std::is_assignable_v<metl::optional<const int>&, int>, "");
  static_assert(std::is_copy_constructible_v<metl::optional<const int>>, "copying still works");
  metl::optional<const int> a(3);
  metl::optional<const int> b(a);
  CHECK(b.has_value());
  CHECK_EQ(*b, 3);
  b.emplace(5);  // the way to replace a const value
  CHECK_EQ(*b, 5);
  static_assert(std::is_same_v<decltype(a.value_or(0)), int>, "value_or returns the unqualified type");
  CHECK_EQ(metl::optional<const int>().value_or(7), 7);

  metl::optional<const point> p(point{1});
  p.emplace(point{2});
  CHECK_EQ(p->x, 2);
  p.reset();
  CHECK(!p.has_value());
}

}  // namespace

int main() {
  optional_of_const();
  return metl_test::exit_code();
}
