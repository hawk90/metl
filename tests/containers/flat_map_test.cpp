#if defined(_MSC_VER)
// The over-aligned values below pad value_type, which pairs an int key with a
// 64-byte value (C4324): the over-alignment is the point. Disabled before the
// headers, so the instantiation sees it whichever state MSVC applies. METL's
// own headers should not need this: #784.
#pragma warning(disable : 4324)
#endif
#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <type_traits>
#include <utility>

#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/static_unordered_map.hpp>

namespace {

// An element whose move constructor may throw (it never does), with a live
// count. Erasing from the middle then relocates through the guarded path, or
// without exceptions (METL_NO_EXCEPTIONS) through a direct one (#770).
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

struct live_throwing_move {
  static int live;
  int value;
  explicit live_throwing_move(int input) noexcept : value(input) { ++live; }
  live_throwing_move(const live_throwing_move& other) noexcept : value(other.value) { ++live; }
  live_throwing_move(live_throwing_move&& other) noexcept(false) : value(other.value) { ++live; }
  live_throwing_move& operator=(const live_throwing_move&) = default;
  live_throwing_move& operator=(live_throwing_move&&) = default;
  ~live_throwing_move() { --live; }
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

  int value;
};

int tracker::constructions = 0;
int tracker::destructions = 0;

// Small string view used to exercise heterogeneous lookup.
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

// #316: emplace and try_emplace are constrained on the key and value they
// build, so detection (and ranges::to) sees them as unusable instead of failing
// inside them; and the map has a difference_type, as a container must.
namespace emplace_constraints {
template <typename M, typename K, typename V, typename = void>
struct can_emplace : std::false_type {};
template <typename M, typename K, typename V>
struct can_emplace<M,
                   K,
                   V,
                   std::void_t<decltype(std::declval<M&>().emplace(std::declval<K>(), std::declval<V>()))>>
    : std::true_type {};
using map = metl::flat_map<int, int, 4>;
static_assert(can_emplace<map, int, int>::value, "a key and a value emplace");
static_assert(!can_emplace<map, map::iterator, map::value_type>::value,
              "an iterator is not a key, as ranges::to's emplace(end(), x) asks");
static_assert(std::is_same_v<map::difference_type, std::ptrdiff_t>, "flat_map has a difference_type");
static_assert(std::is_same_v<metl::flat_set<int, 4>::difference_type, std::ptrdiff_t>,
              "flat_set has a difference_type");
using umap = metl::static_unordered_map<int, int, 4>;
static_assert(!can_emplace<umap, umap::iterator, umap::value_type>::value,
              "the same constraint on static_unordered_map");
}  // namespace emplace_constraints

int main() {
  // --- Backward-compatibility tests with default std::less<int> ---
  metl::flat_map<int, int, 4> map;
  if (!map.empty() || map.capacity() != 4) {
    return 1;
  }

  if (!map.try_emplace(2, 20).second || !map.try_emplace(1, 10).second || !map.try_emplace(3, 30).second) {
    return 2;
  }

  if (map.size() != 3 || map.nth(0).key != 1 || map.nth(1).key != 2 || map.nth(2).key != 3) {
    return 3;
  }

  // The const overloads are separate functions; before this they ran only in
  // the death tests (#442).
  const auto& cmap = map;
  if (cmap.nth(1).value != 20 || cmap.nth(2).value != 30) {
    return 48;
  }

  if (!map.contains(2) || map.contains(9)) {
    return 4;
  }

  // The const find and find_value, on their own: contains goes through neither.
  // 9 is past every key (index == size), 0 is before the first (the comparator
  // rejects it).
  const auto const_it = cmap.find(2);
  if (const_it == cmap.end() || const_it->value != 20 || cmap.find(9) != cmap.end() ||
      cmap.find(0) != cmap.end()) {
    return 49;
  }
  const int* const_hit = cmap.find_value(2);
  if (const_hit == nullptr || *const_hit != 20 || cmap.find_value(9) != nullptr ||
      cmap.find_value(0) != nullptr) {
    return 50;
  }

  auto lower = map.lower_bound(2);
  auto upper = map.upper_bound(2);
  if (lower == map.end() || lower->key != 2 || upper == map.end() || upper->key != 3) {
    return 5;
  }

  auto missing_lower = map.lower_bound(4);
  auto missing_upper = map.upper_bound(0);
  if (missing_lower != map.end() || missing_upper != map.begin()) {
    return 6;
  }

  const auto found = map.find(3);
  if (found == map.end() || found->value != 30) {
    return 7;
  }

  if (map.try_emplace(2, 99).second) {
    return 8;
  }

  // An existing key is assigned, not inserted: {iterator to it, false}.
  const auto assigned = map.try_insert_or_assign(2, 25);
  if (assigned.second || assigned.first == map.end() || assigned.first->value != 25) {
    return 9;
  }

  if (!map.erase(1) || map.contains(1) || map.nth(0).key != 2) {
    return 10;
  }

  if (map.erase(8)) {
    return 11;
  }

  // equal_range tests on default-compared map.
  if (!map.try_emplace(1, 11).second) {
    return 12;
  }
  // map keys are now {1, 2, 3}
  {
    auto rng = map.equal_range(2);
    if (rng.first == map.end() || rng.first->key != 2) {
      return 13;
    }
    if (rng.second == map.end() || rng.second->key != 3) {
      return 14;
    }
    auto missing = map.equal_range(9);
    if (missing.first != map.end() || missing.second != map.end()) {
      return 15;
    }
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::flat_map<int, tracker, 2> tracked;
    tracked.emplace(2, tracker(20));
    tracked.emplace(1, tracker(10));

    if (tracked.nth(0).key != 1 || tracked.nth(0).value.value != 10 || tracked.nth(1).value.value != 20) {
      return 16;
    }

    tracked.clear();
  }

  if (tracker::constructions != tracker::destructions) {
    return 17;
  }

  // --- Custom non-transparent Compare (reverse order) ---
  {
    metl::flat_map<int, int, 4, int_greater> rmap;
    if (!rmap.try_emplace(1, 100).second || !rmap.try_emplace(3, 300).second ||
        !rmap.try_emplace(2, 200).second) {
      return 46;
    }

    // Stored in descending order.
    if (rmap.nth(0).key != 3 || rmap.nth(1).key != 2 || rmap.nth(2).key != 1) {
      return 18;
    }

    if (!rmap.contains(2) || rmap.contains(99)) {
      return 19;
    }

    const auto p = rmap.find(2);
    if (p == rmap.end() || p->value != 200) {
      return 20;
    }

    // lower_bound with reverse: first element NOT > key.
    auto lb = rmap.lower_bound(2);
    if (lb == rmap.end() || lb->key != 2) {
      return 21;
    }

    if (!rmap.erase(3) || rmap.contains(3) || rmap.nth(0).key != 2) {
      return 22;
    }
  }

  // --- Heterogeneous lookup with const char* + cstr_less ---
  {
    metl::flat_map<const char*, int, 4, cstr_less> smap;
    if (!smap.try_emplace("banana", 2).second || !smap.try_emplace("apple", 1).second ||
        !smap.try_emplace("cherry", 3).second) {
      return 47;
    }

    // Sorted in strcmp order: apple, banana, cherry.
    if (std::strcmp(smap.nth(0).key, "apple") != 0) {
      return 23;
    }
    if (std::strcmp(smap.nth(1).key, "banana") != 0) {
      return 24;
    }
    if (std::strcmp(smap.nth(2).key, "cherry") != 0) {
      return 25;
    }

    // Heterogeneous lookup via cstr_view (a different type than const char*).
    cstr_view vb{"banana"};
    const auto pb = smap.find(vb);
    if (pb == smap.end() || pb->value != 2) {
      return 26;
    }

    cstr_view va{"apple"};
    cstr_view vmissing{"kiwi"};
    if (!smap.contains(va) || smap.contains(vmissing)) {
      return 27;
    }

    // Heterogeneous lower_bound / upper_bound.
    cstr_view vc{"cherry"};
    auto lb = smap.lower_bound(vc);
    if (lb == smap.end() || std::strcmp(lb->key, "cherry") != 0) {
      return 28;
    }
    auto ub = smap.upper_bound(va);
    if (ub == smap.end() || std::strcmp(ub->key, "banana") != 0) {
      return 29;
    }

    // Heterogeneous equal_range.
    auto rng = smap.equal_range(vc);
    if (rng.first == smap.end() || std::strcmp(rng.first->key, "cherry") != 0) {
      return 30;
    }
    if (rng.second != smap.end()) {
      return 31;
    }

    // Heterogeneous erase.
    if (!smap.erase(vb)) {
      return 32;
    }
    if (smap.contains(vb)) {
      return 33;
    }
  }

  // --- key_comp accessor ---
  {
    metl::flat_map<int, int, 4> dmap;
    auto kc = dmap.key_comp();
    if (kc(2, 1) || !kc(1, 2)) {
      return 34;
    }
  }

  // ---- relational operators -------------------------------------------------
  // std::map has all six; this had none, so two maps could not be compared at
  // all. Cross-capacity like fixed_vector's and fixed_string's: capacity is a
  // storage decision, not part of the value.
  {
    metl::flat_map<int, int, 4> a;
    metl::flat_map<int, int, 4> b;
    metl::flat_map<int, int, 8> wide;  // same entries, different capacity
    for (int i = 1; i <= 2; ++i) {
      if (!a.try_emplace(i, i * 10).second || !b.try_emplace(i, i * 10).second ||
          !wide.try_emplace(i, i * 10).second) {
        return 35;
      }
    }

    if (!(a == b) || (a != b)) {
      return 36;
    }
    if (!(a == wide) || (a != wide)) {
      return 37;  // capacity must not affect equality
    }
    if (!(a <= b) || !(a >= b) || (a < b) || (a > b)) {
      return 38;
    }

    // Same keys, one differing value: ordering falls through to the value.
    metl::flat_map<int, int, 4> higher_value;
    if (!higher_value.try_emplace(1, 10).second || !higher_value.try_emplace(2, 21).second) {
      return 39;
    }
    if ((a == higher_value) || !(a < higher_value) || !(higher_value > a)) {
      return 40;
    }

    // A prefix orders before the longer sequence.
    metl::flat_map<int, int, 4> prefix;
    if (!prefix.try_emplace(1, 10).second) {
      return 41;
    }
    if (!(prefix < a) || !(a > prefix) || !(prefix <= a) || (prefix >= a)) {
      return 42;
    }

    // A differing KEY outranks the value comparison.
    metl::flat_map<int, int, 4> higher_key;
    if (!higher_key.try_emplace(1, 10).second || !higher_key.try_emplace(3, 0).second) {
      return 43;
    }
    if (!(a < higher_key)) {
      return 44;  // key 2 < key 3 decides it, whatever the values are
    }

    // The lhs-greater branches, called as operator< directly (operator> only
    // ever reaches them with the operands swapped). A greater key or value
    // decides `false` even where a later value, or the size, would say `true`.
    CHECK(!(higher_key < a));  // key 3 > key 2, though value 0 < 20
    metl::flat_map<int, int, 4> longer;
    CHECK(longer.try_emplace(1, 10).second);
    CHECK(longer.try_emplace(2, 20).second);
    CHECK(longer.try_emplace(3, 30).second);
    CHECK(!(higher_value < longer));  // value 21 > 20, though size 2 < 3
    CHECK(higher_value > longer);
    CHECK(!(higher_value <= longer));

    // Empty compares equal to empty and below anything non-empty.
    const metl::flat_map<int, int, 4> empty_a;
    const metl::flat_map<int, int, 8> empty_b;
    if (!(empty_a == empty_b) || !(empty_a < a) || (a < empty_a)) {
      return 45;
    }
  }

  // A heterogeneous equal_range returns every element the key matches, not
  // just the first.
  {
    metl::flat_map<int, int, 8, by_decade> m;
    for (int k : {5, 10, 11, 12, 20}) {
      CHECK(m.try_emplace(k, k * 2).second);
    }
    auto range = m.equal_range(decade{1});
    CHECK_EQ(range.first->key, 10);
    CHECK_EQ(range.second - range.first, 3);
    const auto& cm = m;
    auto crange = cm.equal_range(decade{1});
    CHECK_EQ(crange.second - crange.first, 3);
    CHECK_EQ(crange.second->key, 20);
  }

  // Every lookup of a key above every key misses without reading the slot
  // past size(): erasing the largest key leaves that slot holding a destroyed
  // entry, so each lookup must check the index against size() first. The key
  // type counts a comparison that reads a destroyed key (#770).
  {
    using stale_map = metl::flat_map<live_key, int, 4, live_less>;
    stale_map m;
    for (int k : {1, 3, 5}) {
      CHECK(m.try_emplace(live_key(k), k * 10).second);
    }
    CHECK(m.erase(live_key(5)));
    CHECK_EQ(m.size(), std::size_t{2});
    g_dead_reads = 0;
    const stale_map& cm = m;
    const live_key five(5);
    CHECK(!m.contains(five));
    CHECK(!m.contains(5L));
    CHECK(m.find(five) == m.end());
    CHECK(cm.find(five) == cm.end());
    CHECK(m.find(5L) == m.end());
    CHECK(cm.find(5L) == cm.end());
    CHECK(m.find_value(five) == nullptr);
    CHECK(cm.find_value(five) == nullptr);
    CHECK(m.find_value(5L) == nullptr);
    CHECK(cm.find_value(5L) == nullptr);
    CHECK(!m.erase(5L));
    CHECK(!m.erase(five));
    CHECK_EQ(m.size(), std::size_t{2});
    CHECK_EQ(g_dead_reads, 0);
    // Present-key checks on insert: the key is absent, so it goes in.
    const auto emplaced = m.try_emplace(live_key(5), 52);
    CHECK(emplaced.second);
    CHECK_EQ(emplaced.first->value, 52);
    CHECK(m.erase(five));
    CHECK(m.try_insert_or_assign(live_key(5), 54).second);
    CHECK_EQ(m.size(), std::size_t{3});
    CHECK_EQ(g_dead_reads, 0);
  }

  // Erase from the middle with a value whose move may throw: the later
  // elements move down, and every one moved from is destroyed exactly once.
  {
    metl::flat_map<int, live_throwing_move, 4> m;
    for (int k = 1; k <= 4; ++k) {
      CHECK(m.try_emplace(k, k * 10).second);
    }
    CHECK_EQ(live_throwing_move::live, 4);
    CHECK(m.erase(2));
    CHECK_EQ(m.size(), std::size_t{3});
    CHECK_EQ(live_throwing_move::live, 3);
    CHECK_EQ(m.begin()[1].value.value, 30);
    CHECK_EQ(m.begin()[2].value.value, 40);
  }
  CHECK_EQ(live_throwing_move::live, 0);

  // Over-aligned values start on their alignment after an insert shifts them.
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::flat_map<int, over_aligned, 4> m;
    const int keys[] = {3, 1, 2};
    for (int k : keys) {
      CHECK(m.try_emplace(k, over_aligned{k, {}}).second);
    }
    for (const auto& entry : m) {
      CHECK(on_64(&entry.value));
    }
  }

  return metl_test::exit_code();
}
