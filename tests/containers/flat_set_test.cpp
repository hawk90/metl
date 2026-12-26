#include "metl_check.hpp"

#include <cstdint>
#include <cstring>
#include <functional>
#include <type_traits>
#include <utility>

#include <metl/flat_set.hpp>

namespace {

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

inline bool operator<(const over_aligned& a, const over_aligned& b) noexcept {
  return a.value < b.value;
}

// An element whose move constructor may throw (it never does), with a live
// count. Erasing from the middle then relocates through the guarded path, or
// without exceptions (METL_NO_EXCEPTIONS) through a direct one (#770).
struct live_throwing_move {
  static int live;
  int value;
  explicit live_throwing_move(int input) noexcept : value(input) { ++live; }
  live_throwing_move(const live_throwing_move& other) noexcept : value(other.value) { ++live; }
  live_throwing_move(live_throwing_move&& other) noexcept(false) : value(other.value) { ++live; }
  live_throwing_move& operator=(const live_throwing_move&) = default;
  live_throwing_move& operator=(live_throwing_move&&) = default;
  ~live_throwing_move() { --live; }
  friend bool operator<(const live_throwing_move& a, const live_throwing_move& b) noexcept {
    return a.value < b.value;
  }
};

int live_throwing_move::live = 0;

struct tracker {
  static int constructions;
  static int destructions;

  tracker() : value(0) { ++constructions; }
  explicit tracker(int input) : value(input) { ++constructions; }
  tracker(const tracker& other) : value(other.value) { ++constructions; }
  tracker(tracker&& other) noexcept : value(other.value) { ++constructions; }
  ~tracker() { ++destructions; }

  tracker& operator=(const tracker& other) {
    value = other.value;
    return *this;
  }

  tracker& operator=(tracker&& other) noexcept {
    value = other.value;
    return *this;
  }

  friend bool operator<(const tracker& lhs, const tracker& rhs) { return lhs.value < rhs.value; }

  int value;
};

int tracker::constructions = 0;
int tracker::destructions = 0;

struct cstr_view {
  const char* ptr;
};

// Transparent comparator over const char* / cstr_view using strcmp.
struct cstr_less {
  using is_transparent = void;

  bool operator()(const char* a, const char* b) const noexcept { return std::strcmp(a, b) < 0; }
  bool operator()(const char* a, cstr_view b) const noexcept { return std::strcmp(a, b.ptr) < 0; }
  bool operator()(cstr_view a, const char* b) const noexcept { return std::strcmp(a.ptr, b) < 0; }
  bool operator()(cstr_view a, cstr_view b) const noexcept { return std::strcmp(a.ptr, b.ptr) < 0; }
};

// Moves construct without throwing; move assignment may throw (#752).
struct throwing_assign {
  int value;
  explicit throwing_assign(int input) noexcept : value(input) {}
  throwing_assign(throwing_assign&&) noexcept = default;
  throwing_assign(const throwing_assign&) = default;
  throwing_assign& operator=(throwing_assign&& other) noexcept(false) {
    value = other.value;
    return *this;
  }
  throwing_assign& operator=(const throwing_assign&) = default;
  ~throwing_assign() = default;
  friend bool operator<(const throwing_assign& lhs, const throwing_assign& rhs) {
    return lhs.value < rhs.value;
  }
};

// Reverse comparator (non-transparent) for testing custom Compare.
struct int_greater {
  bool operator()(int a, int b) const noexcept { return a > b; }
};

// Transparent comparator that orders ints by their tens digit when one side
// is a `decade`: a heterogeneous key that matches several elements (#755).
struct decade {
  int tens;
};
struct by_decade {
  using is_transparent = void;

  bool operator()(int a, int b) const noexcept { return a < b; }
  bool operator()(int a, decade b) const noexcept { return a / 10 < b.tens; }
  bool operator()(decade a, int b) const noexcept { return a.tens < b / 10; }
};

// Marks itself dead when destroyed, so a comparison that reads a destroyed key,
// such as the stale slot past size() after an erase, is counted (#770). The
// mark is a volatile write, so the store in the destructor is not dropped as
// dead; no address is recorded anywhere.
constexpr std::uint32_t k_key_alive = 0x600DCAFEu;
constexpr std::uint32_t k_key_dead = 0xDEADBEEFu;
int g_dead_reads = 0;

struct live_key {
  int value;
  volatile std::uint32_t state;
  explicit live_key(int v) : value(v), state(k_key_alive) {}
  live_key(const live_key& other) : value(other.value), state(k_key_alive) {}
  live_key(live_key&& other) noexcept : value(other.value), state(k_key_alive) {}
  live_key& operator=(const live_key& other) {
    value = other.value;
    return *this;
  }
  live_key& operator=(live_key&& other) noexcept {
    value = other.value;
    return *this;
  }
  ~live_key() { state = k_key_dead; }
};

struct live_less {
  using is_transparent = void;

  static int read(const live_key& k) {
    if (k.state != k_key_alive) {
      ++g_dead_reads;
    }
    return k.value;
  }
  bool operator()(const live_key& a, const live_key& b) const { return read(a) < read(b); }
  bool operator()(const live_key& a, long b) const { return read(a) < b; }
  bool operator()(long a, const live_key& b) const { return a < read(b); }
};

}  // namespace

int main() {
  metl::flat_set<int, 4> set;
  CHECK(set.empty());
  CHECK_EQ(set.capacity(), 4u);

  CHECK(set.try_emplace(2).second);
  CHECK(set.try_emplace(1).second);
  CHECK(set.try_emplace(3).second);

  if (CHECK_EQ(set.size(), 3u)) {
    CHECK_EQ(set.nth(0), 1);
    CHECK_EQ(set.nth(1), 2);
    CHECK_EQ(set.nth(2), 3);

    // The const overloads are separate functions (#442).
    const auto& cset = set;
    CHECK_EQ(cset.nth(0), 1);
    CHECK_EQ(cset.nth(2), 3);
  }

  CHECK(set.contains(2));
  CHECK(!set.contains(9));

  auto lower = set.lower_bound(2);
  auto upper = set.upper_bound(2);
  if (CHECK(lower != set.end())) {
    CHECK_EQ(*lower, 2);
  }
  if (CHECK(upper != set.end())) {
    CHECK_EQ(*upper, 3);
  }

  auto missing_lower = set.lower_bound(4);
  auto missing_upper = set.upper_bound(0);
  CHECK(missing_lower == set.end());
  CHECK(missing_upper == set.begin());

  const auto found = set.find(3);
  if (CHECK(found != set.end())) {
    CHECK_EQ(*found, 3);
  }

  CHECK(!set.try_emplace(2).second);

  CHECK(set.erase(1));
  CHECK(!set.contains(1));
  if (CHECK_EQ(set.size(), 2u)) {
    CHECK_EQ(set.nth(0), 2);
  }

  CHECK(!set.erase(8));

  // equal_range tests.
  CHECK(set.try_emplace(1).second);
  // set is now {1, 2, 3}
  {
    auto rng = set.equal_range(2);
    if (CHECK(rng.first != set.end())) {
      CHECK_EQ(*rng.first, 2);
    }
    if (CHECK(rng.second != set.end())) {
      CHECK_EQ(*rng.second, 3);
    }
    auto missing = set.equal_range(9);
    CHECK(missing.first == set.end());
    CHECK(missing.second == set.end());
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::flat_set<tracker, 2> tracked;
    tracked.emplace(tracker(20));
    tracked.emplace(tracker(10));

    if (CHECK_EQ(tracked.size(), 2u)) {
      CHECK_EQ(tracked.nth(0).value, 10);
      CHECK_EQ(tracked.nth(1).value, 20);
    }

    tracked.clear();
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);

  // --- Custom non-transparent Compare (reverse order) ---
  {
    metl::flat_set<int, 4, int_greater> rset;
    CHECK(rset.try_emplace(1).second);
    CHECK(rset.try_emplace(3).second);
    CHECK(rset.try_emplace(2).second);

    if (CHECK_EQ(rset.size(), 3u)) {
      CHECK_EQ(rset.nth(0), 3);
      CHECK_EQ(rset.nth(1), 2);
      CHECK_EQ(rset.nth(2), 1);
    }

    CHECK(rset.contains(2));
    CHECK(!rset.contains(99));

    CHECK(rset.erase(3));
    CHECK(!rset.contains(3));
    if (CHECK_EQ(rset.size(), 2u)) {
      CHECK_EQ(rset.nth(0), 2);
    }
  }

  // --- Heterogeneous lookup with const char* + cstr_less ---
  {
    metl::flat_set<const char*, 4, cstr_less> sset;
    CHECK(sset.try_emplace("banana").second);
    CHECK(sset.try_emplace("apple").second);
    CHECK(sset.try_emplace("cherry").second);

    if (CHECK_EQ(sset.size(), 3u)) {
      CHECK_EQ(std::strcmp(sset.nth(0), "apple"), 0);
      CHECK_EQ(std::strcmp(sset.nth(1), "banana"), 0);
      CHECK_EQ(std::strcmp(sset.nth(2), "cherry"), 0);
    }

    // Heterogeneous find/contains via cstr_view.
    cstr_view vb{"banana"};
    const auto pb = sset.find(vb);
    if (CHECK(pb != sset.end())) {
      CHECK_EQ(std::strcmp(*pb, "banana"), 0);
    }

    cstr_view va{"apple"};
    cstr_view vmissing{"kiwi"};
    CHECK(sset.contains(va));
    CHECK(!sset.contains(vmissing));

    // Heterogeneous lower_bound / upper_bound.
    cstr_view vc{"cherry"};
    auto lb = sset.lower_bound(vc);
    if (CHECK(lb != sset.end())) {
      CHECK_EQ(std::strcmp(*lb, "cherry"), 0);
    }
    auto ub = sset.upper_bound(va);
    if (CHECK(ub != sset.end())) {
      CHECK_EQ(std::strcmp(*ub, "banana"), 0);
    }

    // Heterogeneous equal_range.
    auto rng = sset.equal_range(vc);
    if (CHECK(rng.first != sset.end())) {
      CHECK_EQ(std::strcmp(*rng.first, "cherry"), 0);
    }
    CHECK(rng.second == sset.end());

    // Heterogeneous erase.
    CHECK(sset.erase(vb));
    CHECK(!sset.contains(vb));
  }

  // --- key_comp / value_comp accessors ---
  {
    metl::flat_set<int, 4> dset;
    auto kc = dset.key_comp();
    auto vc = dset.value_comp();
    CHECK(!kc(2, 1));
    CHECK(kc(1, 2));
    CHECK(!vc(2, 1));
    CHECK(vc(1, 2));
  }

  // ---- relational operators -------------------------------------------------
  {
    metl::flat_set<int, 4> a;
    metl::flat_set<int, 4> b;
    metl::flat_set<int, 8> wide;
    for (int key : {3, 1}) {  // inserted out of order; the set stores them sorted
      CHECK(a.try_emplace(key).second);
      CHECK(b.try_emplace(key).second);
      CHECK(wide.try_emplace(key).second);
    }

    CHECK(a == b);
    CHECK(!(a != b));
    // The capacity must not affect equality.
    CHECK(a == wide);
    CHECK(!(a != wide));
    CHECK(a <= b);
    CHECK(a >= b);
    CHECK(!(a < b));
    CHECK(!(a > b));

    metl::flat_set<int, 4> higher;
    CHECK(higher.try_emplace(1).second);
    CHECK(higher.try_emplace(4).second);
    CHECK(!(a == higher));
    CHECK(a < higher);
    CHECK(higher > a);

    metl::flat_set<int, 4> prefix;
    CHECK(prefix.try_emplace(1).second);
    CHECK(prefix < a);
    CHECK(a > prefix);
    CHECK(prefix <= a);
    CHECK(!(prefix >= a));

    const metl::flat_set<int, 4> empty_a;
    const metl::flat_set<int, 8> empty_b;
    CHECK(empty_a == empty_b);
    CHECK(empty_a < a);
    CHECK(!(a < empty_a));
  }

  // Move assignment only move-constructs elements, so it is noexcept whenever
  // that is, whatever the elements' move assignment says (#752), as the move
  // constructor and flat_map's move assignment are.
  {
    using set_t = metl::flat_set<throwing_assign, 4>;
    CHECK(std::is_nothrow_move_assignable_v<set_t>);
    CHECK(std::is_nothrow_move_constructible_v<set_t>);
    set_t from;
    set_t to;
    (void)from.try_emplace(2);
    (void)from.try_emplace(1);
    (void)to.try_emplace(7);
    to = std::move(from);
    if (CHECK_EQ(to.size(), 2u)) {
      CHECK_EQ(to.nth(0).value, 1);
      CHECK_EQ(to.nth(1).value, 2);
    }
  }

  // A heterogeneous equal_range returns every element the key matches, not
  // just the first (#755).
  {
    metl::flat_set<int, 8, by_decade> s;
    for (int k : {5, 10, 11, 12, 20}) {
      CHECK(s.try_emplace(k).second);
    }
    const auto range = s.equal_range(decade{1});
    if (CHECK_EQ(range.second - range.first, 3) && CHECK(range.second != s.end())) {
      CHECK_EQ(*range.first, 10);
      CHECK_EQ(*range.second, 20);
    }
    const auto& cs = s;
    const auto crange = cs.equal_range(decade{1});
    CHECK_EQ(crange.second - crange.first, 3);
  }

  // Every lookup of a key above every key misses without reading the slot
  // past size(): erasing the largest key leaves that slot holding a destroyed
  // key, so each lookup must check the index against size() first. The key
  // type counts a comparison that reads a destroyed key (#770).
  {
    using stale_set = metl::flat_set<live_key, 4, live_less>;
    stale_set s;
    for (int k : {1, 3, 5}) {
      CHECK(s.try_emplace(live_key(k)).second);
    }
    CHECK(s.erase(live_key(5)));
    CHECK_EQ(s.size(), 2u);
    g_dead_reads = 0;
    const stale_set& cs = s;
    const live_key five(5);
    CHECK(!s.contains(five));
    CHECK(!s.contains(5L));
    CHECK(s.find(five) == s.end());
    CHECK(cs.find(five) == cs.end());
    CHECK(s.find(5L) == s.end());
    CHECK(cs.find(5L) == cs.end());
    CHECK(!s.erase(5L));
    CHECK(!s.erase(five));
    CHECK_EQ(s.size(), 2u);
    CHECK_EQ(g_dead_reads, 0);
    // Present-key checks on insert: the key is absent, so it goes in.
    CHECK(s.try_emplace(live_key(5)).second);
    CHECK_EQ(s.size(), 3u);
    CHECK_EQ(g_dead_reads, 0);
  }

  // Erase from the middle with an element whose move may throw: the later
  // elements move down, and every one moved from is destroyed exactly once.
  {
    metl::flat_set<live_throwing_move, 4> s;
    for (int k = 1; k <= 4; ++k) {
      CHECK(s.try_emplace(live_throwing_move(k)).second);
    }
    const live_throwing_move two(2);
    CHECK_EQ(live_throwing_move::live, 5);
    CHECK(s.erase(two));
    CHECK_EQ(live_throwing_move::live, 4);
    if (CHECK_EQ(s.size(), 3u)) {
      CHECK_EQ(s.begin()[1].value, 3);
      CHECK_EQ(s.begin()[2].value, 4);
    }
  }
  CHECK_EQ(live_throwing_move::live, 0);

  // Over-aligned keys start on their alignment after an insert shifts them.
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::flat_set<over_aligned, 4> s;
    const int keys[] = {3, 1, 2};
    for (int k : keys) {
      CHECK(s.try_emplace(over_aligned{k, {}}).second);
    }
    for (const over_aligned& e : s) {
      CHECK(on_64(&e));
    }
  }

  return metl_test::exit_code();
}
