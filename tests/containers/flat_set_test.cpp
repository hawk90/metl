#include <cstdint>
#include <cstring>
#include <functional>
#include <type_traits>
#include <utility>

#include <metl/flat_set.hpp>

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

inline bool operator<(const over_aligned& a, const over_aligned& b) noexcept {
  return a.value < b.value;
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
  // --- Backward-compatibility tests with default std::less<int> ---
  metl::flat_set<int, 4> set;
  if (!set.empty() || set.capacity() != 4) {
    return 1;
  }

  if (!set.try_emplace(2).second || !set.try_emplace(1).second || !set.try_emplace(3).second) {
    return 2;
  }

  if (set.size() != 3 || set.nth(0) != 1 || set.nth(1) != 2 || set.nth(2) != 3) {
    return 3;
  }

  // The const overloads are separate functions; before this they ran only in
  // the death tests (#442).
  const auto& cset = set;
  if (cset.nth(0) != 1 || cset.nth(2) != 3) {
    return 43;
  }

  if (!set.contains(2) || set.contains(9)) {
    return 4;
  }

  auto lower = set.lower_bound(2);
  auto upper = set.upper_bound(2);
  if (lower == set.end() || *lower != 2 || upper == set.end() || *upper != 3) {
    return 5;
  }

  auto missing_lower = set.lower_bound(4);
  auto missing_upper = set.upper_bound(0);
  if (missing_lower != set.end() || missing_upper != set.begin()) {
    return 6;
  }

  const auto found = set.find(3);
  if (found == set.end() || *found != 3) {
    return 7;
  }

  if (set.try_emplace(2).second) {
    return 8;
  }

  if (!set.erase(1) || set.contains(1) || set.nth(0) != 2) {
    return 9;
  }

  if (set.erase(8)) {
    return 10;
  }

  // equal_range tests.
  if (!set.try_emplace(1).second) {
    return 11;
  }
  // set is now {1, 2, 3}
  {
    auto rng = set.equal_range(2);
    if (rng.first == set.end() || *rng.first != 2) {
      return 12;
    }
    if (rng.second == set.end() || *rng.second != 3) {
      return 13;
    }
    auto missing = set.equal_range(9);
    if (missing.first != set.end() || missing.second != set.end()) {
      return 14;
    }
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::flat_set<tracker, 2> tracked;
    tracked.emplace(tracker(20));
    tracked.emplace(tracker(10));

    if (tracked.nth(0).value != 10 || tracked.nth(1).value != 20) {
      return 15;
    }

    tracked.clear();
  }

  if (tracker::constructions != tracker::destructions) {
    return 16;
  }

  // --- Custom non-transparent Compare (reverse order) ---
  {
    metl::flat_set<int, 4, int_greater> rset;
    if (!rset.try_emplace(1).second || !rset.try_emplace(3).second || !rset.try_emplace(2).second) {
      return 41;
    }

    if (rset.nth(0) != 3 || rset.nth(1) != 2 || rset.nth(2) != 1) {
      return 17;
    }

    if (!rset.contains(2) || rset.contains(99)) {
      return 18;
    }

    if (!rset.erase(3) || rset.contains(3) || rset.nth(0) != 2) {
      return 19;
    }
  }

  // --- Heterogeneous lookup with const char* + cstr_less ---
  {
    metl::flat_set<const char*, 4, cstr_less> sset;
    if (!sset.try_emplace("banana").second || !sset.try_emplace("apple").second ||
        !sset.try_emplace("cherry").second) {
      return 42;
    }

    if (std::strcmp(sset.nth(0), "apple") != 0) {
      return 20;
    }
    if (std::strcmp(sset.nth(1), "banana") != 0) {
      return 21;
    }
    if (std::strcmp(sset.nth(2), "cherry") != 0) {
      return 22;
    }

    // Heterogeneous find/contains via cstr_view.
    cstr_view vb{"banana"};
    const auto pb = sset.find(vb);
    if (pb == sset.end() || std::strcmp(*pb, "banana") != 0) {
      return 23;
    }

    cstr_view va{"apple"};
    cstr_view vmissing{"kiwi"};
    if (!sset.contains(va) || sset.contains(vmissing)) {
      return 24;
    }

    // Heterogeneous lower_bound / upper_bound.
    cstr_view vc{"cherry"};
    auto lb = sset.lower_bound(vc);
    if (lb == sset.end() || std::strcmp(*lb, "cherry") != 0) {
      return 25;
    }
    auto ub = sset.upper_bound(va);
    if (ub == sset.end() || std::strcmp(*ub, "banana") != 0) {
      return 26;
    }

    // Heterogeneous equal_range.
    auto rng = sset.equal_range(vc);
    if (rng.first == sset.end() || std::strcmp(*rng.first, "cherry") != 0) {
      return 27;
    }
    if (rng.second != sset.end()) {
      return 28;
    }

    // Heterogeneous erase.
    if (!sset.erase(vb)) {
      return 29;
    }
    if (sset.contains(vb)) {
      return 30;
    }
  }

  // --- key_comp / value_comp accessors ---
  {
    metl::flat_set<int, 4> dset;
    auto kc = dset.key_comp();
    auto vc = dset.value_comp();
    if (kc(2, 1) || !kc(1, 2) || vc(2, 1) || !vc(1, 2)) {
      return 31;
    }
  }

  // ---- relational operators -------------------------------------------------
  // Same gap as flat_map: std::set has all six, this had none.
  {
    metl::flat_set<int, 4> a;
    metl::flat_set<int, 4> b;
    metl::flat_set<int, 8> wide;
    for (int key : {3, 1}) {  // inserted out of order; the set stores them sorted
      if (!a.try_emplace(key).second || !b.try_emplace(key).second || !wide.try_emplace(key).second) {
        return 32;
      }
    }

    if (!(a == b) || (a != b)) {
      return 33;
    }
    if (!(a == wide) || (a != wide)) {
      return 34;  // capacity must not affect equality
    }
    if (!(a <= b) || !(a >= b) || (a < b) || (a > b)) {
      return 35;
    }

    metl::flat_set<int, 4> higher;
    if (!higher.try_emplace(1).second || !higher.try_emplace(4).second) {
      return 36;
    }
    if ((a == higher) || !(a < higher) || !(higher > a)) {
      return 37;
    }

    metl::flat_set<int, 4> prefix;
    if (!prefix.try_emplace(1).second) {
      return 38;
    }
    if (!(prefix < a) || !(a > prefix) || !(prefix <= a) || (prefix >= a)) {
      return 39;
    }

    const metl::flat_set<int, 4> empty_a;
    const metl::flat_set<int, 8> empty_b;
    if (!(empty_a == empty_b) || !(empty_a < a) || (a < empty_a)) {
      return 40;
    }
  }

  // Move assignment only move-constructs elements, so it is noexcept whenever
  // that is, whatever the elements' move assignment says (#752), as the move
  // constructor and flat_map's move assignment are.
  {
    using set_t = metl::flat_set<throwing_assign, 4>;
    if (!std::is_nothrow_move_assignable_v<set_t> || !std::is_nothrow_move_constructible_v<set_t>) {
      return 44;
    }
    set_t from;
    set_t to;
    (void)from.try_emplace(2);
    (void)from.try_emplace(1);
    (void)to.try_emplace(7);
    to = std::move(from);
    if (to.size() != 2 || to.nth(0).value != 1 || to.nth(1).value != 2) {
      return 45;
    }
  }

  // A heterogeneous equal_range returns every element the key matches, not
  // just the first (#755).
  {
    metl::flat_set<int, 8, by_decade> s;
    for (int k : {5, 10, 11, 12, 20}) {
      if (!s.try_emplace(k).second) {
        return 46;
      }
    }
    const auto range = s.equal_range(decade{1});
    if (range.second - range.first != 3 || *range.first != 10 || *range.second != 20) {
      return 47;
    }
    const auto& cs = s;
    const auto crange = cs.equal_range(decade{1});
    if (crange.second - crange.first != 3) {
      return 48;
    }
  }

  // Every lookup of a key above every key misses without reading the slot
  // past size(): erasing the largest key leaves that slot holding a destroyed
  // key, so each lookup must check the index against size() first. The key
  // type counts a comparison that reads a destroyed key (#770).
  {
    using stale_set = metl::flat_set<live_key, 4, live_less>;
    stale_set s;
    for (int k : {1, 3, 5}) {
      if (!s.try_emplace(live_key(k)).second) {
        return 49;
      }
    }
    if (!s.erase(live_key(5)) || s.size() != 2) {
      return 50;
    }
    g_dead_reads = 0;
    const stale_set& cs = s;
    const live_key five(5);
    if (s.contains(five) || s.contains(5L) || s.find(five) != s.end() || cs.find(five) != cs.end() ||
        s.find(5L) != s.end() || cs.find(5L) != cs.end()) {
      return 51;
    }
    if (s.erase(5L) || s.erase(five) || s.size() != 2) {
      return 52;
    }
    if (g_dead_reads != 0) {
      return 53;
    }
    // Present-key checks on insert: the key is absent, so it goes in.
    if (!s.try_emplace(live_key(5)).second || s.size() != 3 || g_dead_reads != 0) {
      return 54;
    }
  }

  // Erase from the middle with an element whose move may throw: the later
  // elements move down, and every one moved from is destroyed exactly once.
  {
    metl::flat_set<live_throwing_move, 4> s;
    for (int k = 1; k <= 4; ++k) {
      if (!s.try_emplace(live_throwing_move(k)).second) {
        return 55;
      }
    }
    const live_throwing_move two(2);
    if (live_throwing_move::live != 5 || !s.erase(two)) {
      return 56;
    }
    if (s.size() != 3u || live_throwing_move::live != 4 || s.begin()[1].value != 3 ||
        s.begin()[2].value != 4) {
      return 58;
    }
  }
  if (live_throwing_move::live != 0) {
    return 57;
  }

  // Over-aligned keys start on their alignment after an insert shifts them.
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::flat_set<over_aligned, 4> s;
    const int keys[] = {3, 1, 2};
    for (int k : keys) {
      if (!s.try_emplace(over_aligned{k, {}}).second) {
        return 59;
      }
    }
    for (const over_aligned& e : s) {
      if (!on_64(&e)) {
        return 60;
      }
    }
  }

  return 0;
}
