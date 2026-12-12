#include "metl_check.hpp"

#include <cstdint>
#include <string>

#include <metl/fixed_vector.hpp>

namespace {

// Counts copies apart from moves, so an operation that copies where it should
// move shows at run time (#776); `move_only_value` makes the same point at
// compile time and has no default constructor.
int g_copies = 0;
int g_live = 0;

// An element aligned to 64 bytes, exactly 64 bytes long so no compiler pads it.
// Every slot must start on a 64-byte boundary, wherever it sits (#776).
struct alignas(64) over_aligned {
  int value;
  unsigned char pad[60];
};
static_assert(sizeof(over_aligned) == 64 && alignof(over_aligned) == 64, "over_aligned layout");
inline bool on_64(const void* p) {
  return reinterpret_cast<std::uintptr_t>(p) % 64 == 0;
}

struct copy_counted {
  int value;
  copy_counted() noexcept : value(0) { ++g_live; }
  explicit copy_counted(int input) noexcept : value(input) { ++g_live; }
  copy_counted(const copy_counted& other) noexcept : value(other.value) {
    ++g_live;
    ++g_copies;
  }
  copy_counted(copy_counted&& other) noexcept : value(other.value) { ++g_live; }
  copy_counted& operator=(const copy_counted& other) noexcept {
    value = other.value;
    ++g_copies;
    return *this;
  }
  copy_counted& operator=(copy_counted&& other) noexcept {
    value = other.value;
    return *this;
  }
  ~copy_counted() { --g_live; }
};

struct move_only_value {
  int value;
  explicit move_only_value(int input) noexcept : value(input) {}
  move_only_value(const move_only_value&) = delete;
  move_only_value& operator=(const move_only_value&) = delete;
  move_only_value(move_only_value&&) noexcept = default;
  move_only_value& operator=(move_only_value&&) noexcept = default;
  ~move_only_value() = default;
};

struct tracker {
  static int constructions;
  static int destructions;

  tracker() : value(0) { ++constructions; }
  explicit tracker(int input) : value(input) { ++constructions; }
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

// #316: C++20 three-way comparison, so a struct that defaults its own <=>
// can hold one of these.
#if METL_DETAIL_HAS_THREE_WAY
#include <compare>
// clang-format off
namespace {
struct cmp_record {
  int id;
  metl::fixed_vector<int, 4> field;
  auto operator<=>(const cmp_record&) const = default;
};
struct less_only {
  int value;
  friend bool operator<(const less_only& a, const less_only& b) { return a.value < b.value; }
};
static_assert(!std::three_way_comparable<less_only>);
void three_way_comparison() {
  cmp_record a{1, {}};
  cmp_record b{1, {}};
  CHECK(a.field.try_push_back(1));
  CHECK(b.field.try_push_back(2));
  CHECK(a < b);
  CHECK(std::is_eq(a <=> a));
  metl::fixed_vector<int, 4> shorter;
  metl::fixed_vector<int, 8> longer;
  CHECK(shorter.try_push_back(1));
  CHECK(longer.try_push_back(1));
  CHECK(longer.try_push_back(0));
  CHECK(std::is_lt(shorter <=> longer));  // a prefix orders first, across capacities
  // Elements with < but no <=>: the ordering is built from <, and equal
  // elements are equivalent, not less or greater (#770).
  metl::fixed_vector<less_only, 4> left;
  metl::fixed_vector<less_only, 4> right;
  CHECK(left.try_push_back(less_only{1}));
  CHECK(right.try_push_back(less_only{1}));
  CHECK(std::is_eq(left <=> right));
  CHECK(right.try_push_back(less_only{2}));
  CHECK(left.try_push_back(less_only{3}));
  CHECK(std::is_gt(left <=> right));
  CHECK(std::is_lt(right <=> left));
}
}  // namespace
// clang-format on
#define METL_TEST_THREE_WAY 1
#endif

// #316: a C++20 iterator whose legacy category is input_iterator_tag (its
// reference is a prvalue) is still a forward iterator, and the try_ range forms
// accept it.
#if defined(__cpp_lib_ranges) && __cpp_lib_ranges >= 201911L
#include <ranges>
namespace {
void try_range_forms_take_cxx20_iterators() {
  metl::fixed_vector<int, 8> v;
  auto counted = std::views::iota(0, 3);
  CHECK(v.try_assign(counted.begin(), counted.end()));
  CHECK_EQ(v.size(), 3u);
  const int source[] = {10, 20};
  auto doubled = source | std::views::transform([](int x) { return x * 2; });
  CHECK(v.try_insert(v.end(), doubled.begin(), doubled.end()));
  CHECK_EQ(v.size(), 5u);
  CHECK_EQ(v[4], 40);
  auto too_many = std::views::iota(0, 9);
  CHECK(!v.try_assign(too_many.begin(), too_many.end()));
  CHECK_EQ(v.size(), 5u);  // unchanged on failure
}
}  // namespace
#define METL_TEST_CXX20_RANGES 1
#endif

int main() {
#ifdef METL_TEST_THREE_WAY
  three_way_comparison();
#endif
#ifdef METL_TEST_CXX20_RANGES
  try_range_forms_take_cxx20_iterators();
#endif
  metl::fixed_vector<int, 3> numbers;
  CHECK(numbers.empty());
  CHECK_EQ(numbers.capacity(), 3u);

  CHECK(numbers.try_push_back(1));
  CHECK(numbers.try_emplace_back(2));
  CHECK(numbers.try_push_back(3));

  CHECK(numbers.full());
  CHECK(!numbers.try_push_back(4));

  CHECK_EQ(numbers.front(), 1);
  CHECK_EQ(numbers.back(), 3);
  CHECK_EQ(numbers.size(), 3u);

  auto view = numbers.as_span();
  CHECK_EQ(view.size(), 3u);
  CHECK_EQ(view[1], 2);

  numbers.pop_back();
  CHECK_EQ(numbers.size(), 2u);
  CHECK_EQ(numbers.back(), 2);

  metl::fixed_vector<int, 3> copied(numbers);
  CHECK_EQ(copied.size(), 2u);
  CHECK_EQ(copied[0], 1);
  CHECK_EQ(copied[1], 2);

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::fixed_vector<tracker, 2> tracked;
    tracked.emplace_back(10);
    tracked.emplace_back(20);

    CHECK_EQ(tracked.size(), 2u);
    CHECK_EQ(tracked[0].value, 10);
    CHECK_EQ(tracked[1].value, 20);

    tracked.clear();
    CHECK(tracked.empty());
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);

  // initializer_list ctor.
  metl::fixed_vector<int, 5> il_vec{1, 2, 3, 4};
  CHECK_EQ(il_vec.size(), 4u);
  CHECK_EQ(il_vec[0], 1);
  CHECK_EQ(il_vec[3], 4);

  // at().
  CHECK_EQ(il_vec.at(2), 3);

  // insert(pos, value) at beginning.
  {
    metl::fixed_vector<int, 8> v{2, 3, 4};
    auto it = v.insert(v.begin(), 1);
    CHECK_EQ(*it, 1);
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 2);
    CHECK_EQ(v[3], 4);
  }

  // insert(pos, value) at middle.
  {
    metl::fixed_vector<int, 8> v{1, 2, 4, 5};
    auto it = v.insert(v.begin() + 2, 3);
    CHECK_EQ(*it, 3);
    CHECK_EQ(v.size(), 5u);
    CHECK_EQ(v[2], 3);
    CHECK_EQ(v[3], 4);
    CHECK_EQ(v[4], 5);
  }

  // insert(pos, value) at end.
  {
    metl::fixed_vector<int, 8> v{1, 2, 3};
    auto it = v.insert(v.end(), 4);
    CHECK_EQ(*it, 4);
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v.back(), 4);
  }

  // emplace(pos, args...).
  {
    metl::fixed_vector<int, 8> v{1, 2, 4};
    auto it = v.emplace(v.begin() + 2, 3);
    CHECK_EQ(*it, 3);
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v[2], 3);
    CHECK_EQ(v[3], 4);
  }

  // insert(pos, n, value).
  {
    metl::fixed_vector<int, 8> v{1, 5};
    auto it = v.insert(v.begin() + 1, 3, 9);
    CHECK_EQ(*it, 9);
    CHECK_EQ(v.size(), 5u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 9);
    CHECK_EQ(v[2], 9);
    CHECK_EQ(v[3], 9);
    CHECK_EQ(v[4], 5);
  }

  // insert(pos, n, value) with n > tail.
  {
    metl::fixed_vector<int, 8> v{1, 2};
    v.insert(v.end(), 3, 7);
    CHECK_EQ(v.size(), 5u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 2);
    CHECK_EQ(v[2], 7);
    CHECK_EQ(v[3], 7);
    CHECK_EQ(v[4], 7);
  }

  // insert(pos, n, value) with n=0.
  {
    metl::fixed_vector<int, 8> v{1, 2, 3};
    auto it = v.insert(v.begin() + 1, 0, 99);
    CHECK(it == v.begin() + 1);
    CHECK_EQ(v.size(), 3u);
  }

  // insert(pos, first, last).
  {
    metl::fixed_vector<int, 8> v{1, 5};
    int src[] = {2, 3, 4};
    v.insert(v.begin() + 1, src, src + 3);
    CHECK_EQ(v.size(), 5u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 2);
    CHECK_EQ(v[2], 3);
    CHECK_EQ(v[3], 4);
    CHECK_EQ(v[4], 5);
  }

  // erase(pos).
  {
    metl::fixed_vector<int, 8> v{1, 2, 3, 4, 5};
    auto it = v.erase(v.begin() + 2);
    CHECK_EQ(*it, 4);
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 2);
    CHECK_EQ(v[2], 4);
    CHECK_EQ(v[3], 5);
  }

  // erase(first, last).
  {
    metl::fixed_vector<int, 8> v{1, 2, 3, 4, 5};
    auto it = v.erase(v.begin() + 1, v.begin() + 4);
    CHECK_EQ(*it, 5);
    CHECK_EQ(v.size(), 2u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 5);
  }

  // erase entire range.
  {
    metl::fixed_vector<int, 8> v{1, 2, 3};
    v.erase(v.begin(), v.end());
    CHECK(v.empty());
  }

  // resize(n) shrink and grow.
  {
    metl::fixed_vector<int, 8> v{1, 2, 3, 4, 5};
    v.resize(2);
    CHECK_EQ(v.size(), 2u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 2);
    v.resize(4);
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 2);
    CHECK_EQ(v[2], 0);
    CHECK_EQ(v[3], 0);
  }

  // try_resize to exactly the capacity fits (#776); one past it does not.
  {
    metl::fixed_vector<int, 4> v{1};
    CHECK(v.try_resize(4));
    CHECK_EQ(v.size(), 4u);
    CHECK(!v.try_resize(5));
    CHECK_EQ(v.size(), 4u);
  }

  // resize(n, value).
  {
    metl::fixed_vector<int, 8> v{1, 2};
    v.resize(5, 7);
    CHECK_EQ(v.size(), 5u);
    CHECK_EQ(v[2], 7);
    CHECK_EQ(v[3], 7);
    CHECK_EQ(v[4], 7);
  }

  // assign(n, value).
  {
    metl::fixed_vector<int, 8> v{1, 2, 3};
    v.assign(4, 9);
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v[0], 9);
    CHECK_EQ(v[3], 9);
  }

  // assign(first, last).
  {
    metl::fixed_vector<int, 8> v{1, 2, 3};
    int src[] = {10, 20, 30, 40};
    v.assign(src, src + 4);
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v[0], 10);
    CHECK_EQ(v[3], 40);
  }

  // swap (same size).
  {
    metl::fixed_vector<int, 8> a{1, 2, 3};
    metl::fixed_vector<int, 8> b{7, 8, 9};
    a.swap(b);
    CHECK_EQ(a.size(), 3u);
    CHECK_EQ(a[0], 7);
    CHECK_EQ(b[0], 1);
  }

  // swap (different sizes).
  {
    metl::fixed_vector<int, 8> a{1, 2};
    metl::fixed_vector<int, 8> b{7, 8, 9, 10};
    a.swap(b);
    CHECK_EQ(a.size(), 4u);
    CHECK_EQ(a[0], 7);
    CHECK_EQ(a[3], 10);
    CHECK_EQ(b.size(), 2u);
    CHECK_EQ(b[0], 1);
    CHECK_EQ(b[1], 2);
  }

  // free swap.
  {
    metl::fixed_vector<int, 8> a{1, 2};
    metl::fixed_vector<int, 8> b{9};
    metl::swap(a, b);
    CHECK_EQ(a.size(), 1u);
    CHECK_EQ(a[0], 9);
    CHECK_EQ(b.size(), 2u);
  }

  // reverse iterators.
  {
    metl::fixed_vector<int, 8> v{1, 2, 3, 4};
    int sum = 0;
    int expected = 4;
    for (auto it = v.rbegin(); it != v.rend(); ++it) {
      CHECK_EQ(*it, expected);
      --expected;
      sum += *it;
    }
    CHECK_EQ(sum, 10);
  }

  // const reverse iterators.
  {
    const metl::fixed_vector<int, 4> v{10, 20, 30};
    int expected = 30;
    for (auto it = v.crbegin(); it != v.crend(); ++it) {
      CHECK_EQ(*it, expected);
      expected -= 10;
    }
  }

  // const element access.
  {
    const metl::fixed_vector<int, 4> v{10, 20, 30};
    CHECK_EQ(v.at(1), 20);
    CHECK_EQ(v.back(), 30);
  }

  // comparison operators.
  {
    metl::fixed_vector<int, 4> a{1, 2, 3};
    metl::fixed_vector<int, 4> b{1, 2, 3};
    metl::fixed_vector<int, 4> c{1, 2, 4};
    metl::fixed_vector<int, 4> d{1, 2};
    CHECK(a == b);
    CHECK(!(a != b));
    CHECK(a < c);
    CHECK(d < a);
    CHECK(a <= b);
    CHECK(a >= b);
    CHECK(c > a);
    CHECK(!(a > c));
  }

  // Different capacity comparison.
  {
    metl::fixed_vector<int, 4> a{1, 2, 3};
    metl::fixed_vector<int, 8> b{1, 2, 3};
    CHECK(a == b);
  }

  // erase_if.
  {
    metl::fixed_vector<int, 8> v{1, 2, 3, 4, 5, 6};
    auto removed = metl::erase_if(v, [](int x) { return x % 2 == 0; });
    CHECK_EQ(removed, 3u);
    CHECK_EQ(v.size(), 3u);
    CHECK_EQ(v[0], 1);
    CHECK_EQ(v[1], 3);
    CHECK_EQ(v[2], 5);
  }

  // erase_if removes nothing.
  {
    metl::fixed_vector<int, 8> v{1, 3, 5};
    auto removed = metl::erase_if(v, [](int x) { return x > 100; });
    CHECK_EQ(removed, 0u);
    CHECK_EQ(v.size(), 3u);
  }

  // erase_if removes all.
  {
    metl::fixed_vector<int, 8> v{1, 2, 3};
    auto removed = metl::erase_if(v, [](int) { return true; });
    CHECK_EQ(removed, 3u);
    CHECK(v.empty());
  }

  // tracker lifetime balance after a battery of mutators.
  tracker::constructions = 0;
  tracker::destructions = 0;
  {
    metl::fixed_vector<tracker, 8> v;
    v.emplace_back(1);
    v.emplace_back(2);
    v.emplace_back(3);
    v.insert(v.begin() + 1, tracker(99));
    CHECK_EQ(v.size(), 4u);
    CHECK_EQ(v[1].value, 99);
    v.erase(v.begin());
    v.resize(2);
    v.assign(3, tracker(5));
    CHECK_EQ(v.size(), 3u);
    CHECK_EQ(v[0].value, 5);
    v.clear();
  }
  CHECK_EQ(tracker::constructions, tracker::destructions);

  // Range erase destroys exactly the vacated tail, at the moment of the erase
  // -- not later, when the vector itself goes away.
  tracker::constructions = 0;
  tracker::destructions = 0;
  {
    metl::fixed_vector<tracker, 8> v;
    for (int i = 0; i < 6; ++i) {
      v.emplace_back(i);
    }
    const int live_before = tracker::constructions - tracker::destructions;
    CHECK_EQ(live_before, 6);
    auto it = v.erase(v.begin() + 1, v.begin() + 4);
    CHECK_EQ(it->value, 4);
    CHECK_EQ(v.size(), 3u);
    CHECK_EQ(tracker::constructions - tracker::destructions, 3);
    CHECK_EQ(v[0].value, 0);
    CHECK_EQ(v[1].value, 4);
    CHECK_EQ(v[2].value, 5);
  }
  CHECK_EQ(tracker::constructions, tracker::destructions);

  // try_assign at exactly Capacity fits; one more does not and leaves the
  // contents alone.
  {
    metl::fixed_vector<int, 3> v{9};
    CHECK(v.try_assign(3u, 7));
    CHECK_EQ(v.size(), 3u);
    CHECK_EQ(v[0], 7);
    CHECK_EQ(v[2], 7);
    CHECK(!v.try_assign(4u, 1));
    CHECK_EQ(v.size(), 3u);
    CHECK_EQ(v[0], 7);

    const int exact[3] = {1, 2, 3};
    const int over[4] = {4, 5, 6, 7};
    CHECK(v.try_assign(exact, exact + 3));
    CHECK_EQ(v.size(), 3u);
    CHECK_EQ(v[2], 3);
    CHECK(!v.try_assign(over, over + 4));
    CHECK_EQ(v.size(), 3u);
    CHECK_EQ(v[0], 1);
  }

  // operator== on vectors of different sizes, a common prefix both ways.
  {
    const metl::fixed_vector<int, 4> shorter{1, 2};
    const metl::fixed_vector<int, 4> longer{1, 2, 3};
    CHECK(!(shorter == longer));
    CHECK(!(longer == shorter));
    CHECK(shorter != longer);
    const metl::fixed_vector<int, 8> same{1, 2};
    CHECK(shorter == same);
  }

  // erase(first, first) on a non-trivial T changes nothing. Without the
  // empty-range early return every later element is move-assigned onto
  // itself, which empties a std::string (#755).
  {
    metl::fixed_vector<std::string, 4> v;
    v.push_back(std::string(40, 'a'));
    v.push_back(std::string(40, 'b'));
    v.push_back(std::string(40, 'c'));
    const auto it = v.erase(v.begin() + 1, v.begin() + 1);
    CHECK(it == v.begin() + 1);
    CHECK_EQ(v.size(), 3u);
    CHECK(v[0] == std::string(40, 'a'));
    CHECK(v[1] == std::string(40, 'b'));
    CHECK(v[2] == std::string(40, 'c'));
  }

  // Middle insert and erase, range erase and resize only move (#776).
  {
    g_copies = 0;
    metl::fixed_vector<copy_counted, 6> v;
    for (int k = 1; k <= 4; ++k) {
      (void)v.emplace_back(k);
    }
    (void)v.insert(v.begin() + 1, copy_counted(9));  // 1 9 2 3 4
    (void)v.erase(v.begin() + 2);                    // 1 9 3 4
    (void)v.erase(v.begin(), v.begin() + 1);         // 9 3 4
    v.resize(5);
    v.resize(2);  // 9 3
    CHECK_EQ(g_copies, 0);
    CHECK_EQ(v.size(), 2u);
    CHECK_EQ(v[0].value, 9);
    CHECK_EQ(v[1].value, 3);
    CHECK_EQ(g_live, 2);
  }
  CHECK_EQ(g_live, 0);
  {
    metl::fixed_vector<move_only_value, 4> v;
    (void)v.emplace_back(1);
    (void)v.emplace_back(2);
    (void)v.insert(v.begin(), move_only_value(0));  // 0 1 2
    (void)v.erase(v.begin() + 1);                   // 0 2
    CHECK_EQ(v.size(), 2u);
    CHECK_EQ(v[0].value, 0);
    CHECK_EQ(v[1].value, 2);
  }

  // Over-aligned elements start on their alignment (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::fixed_vector<over_aligned, 4> v;
    for (int k = 0; k < 3; ++k) {
      (void)v.emplace_back(over_aligned{k, {}});
    }
    for (const over_aligned& e : v) {
      CHECK(on_64(&e));
    }
  }
  // Capacity 1 (#776): insert at begin and at end, erase, swap. Assigning its
  // own range stops, as at any capacity: self_range_test.
  {
    metl::fixed_vector<int, 1> v;
    (void)v.insert(v.begin(), 5);
    CHECK_EQ(v.size(), 1u);
    CHECK_EQ(v[0], 5);
    (void)v.erase(v.begin());
    CHECK(v.empty());
    (void)v.insert(v.end(), 6);
    CHECK_EQ(v[0], 6);
    metl::fixed_vector<int, 1> other;
    (void)other.emplace_back(7);
    v.swap(other);
    CHECK_EQ(v[0], 7);
    CHECK_EQ(other[0], 6);
  }

  return metl_test::exit_code();
}
