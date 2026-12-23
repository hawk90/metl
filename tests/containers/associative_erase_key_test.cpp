// What erase(key) returns and how many elements it takes, on the four
// associative containers (#785).
//
// - It returns bool: whether an element was erased.
// - Given a key of another type, it erases ONE element even when the comparison
//   matches several to that key. std erases all of them. Changing that would
//   make existing calls erase more without a word, so it is pinned here.
// - `while (c.erase(key)) {}` erases all of them, as the headers say.

#include "metl_check.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

// Matches every number with the same tens: 11, 12 and 13 to tens{1}.
struct tens {
  int value;
};

struct less {
  using is_transparent = void;
  bool operator()(int a, int b) const noexcept { return a < b; }
  bool operator()(int a, tens b) const noexcept { return a / 10 < b.value; }
  bool operator()(tens a, int b) const noexcept { return a.value < b / 10; }
};

struct hash {
  using is_transparent = void;
  std::size_t operator()(int a) const noexcept { return static_cast<std::size_t>(a / 10); }
  std::size_t operator()(tens a) const noexcept { return static_cast<std::size_t>(a.value); }
};

struct equal {
  using is_transparent = void;
  bool operator()(int a, int b) const noexcept { return a == b; }
  bool operator()(int a, tens b) const noexcept { return a / 10 == b.value; }
  bool operator()(tens a, int b) const noexcept { return a.value == b / 10; }
};

template <typename C>
void add(C& c, int key) {
  if constexpr (std::is_same_v<typename C::value_type, int>) {
    CHECK(c.emplace(key).second);
  } else {
    CHECK(c.emplace(key, -key).second);
  }
}

template <typename C>
void erases_one_and_says_so() {
  static_assert(std::is_same_v<decltype(std::declval<C&>().erase(1)), bool>);
  static_assert(std::is_same_v<decltype(std::declval<C&>().erase(tens{1})), bool>);

  C c;
  for (const int key : {25, 12, 11, 13}) {
    add(c, key);
  }

  CHECK(!c.erase(99));
  CHECK(!c.erase(tens{9}));
  CHECK_EQ(c.size(), 4u);

  // One of the three, whichever; the others and 25 stay.
  CHECK(c.erase(tens{1}));
  CHECK_EQ(c.size(), 3u);
  CHECK(c.contains(tens{1}));
  CHECK(c.contains(25));

  int more = 0;
  while (c.erase(tens{1})) {
    ++more;
  }
  CHECK_EQ(more, 2);
  CHECK(!c.contains(tens{1}));
  CHECK_EQ(c.size(), 1u);

  CHECK(c.erase(25));
  CHECK(!c.erase(25));
  CHECK(c.empty());
}

}  // namespace

int main() {
  erases_one_and_says_so<metl::flat_map<int, int, 8, less>>();
  erases_one_and_says_so<metl::flat_set<int, 8, less>>();
  erases_one_and_says_so<metl::static_unordered_map<int, int, 8, hash, equal>>();
  erases_one_and_says_so<metl::static_unordered_set<int, 8, hash, equal>>();
  return metl_test::exit_code();
}
