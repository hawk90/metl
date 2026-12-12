#include <cstddef>
#include <cstdint>
#include <functional>
#include <type_traits>

#include <metl/fixed_string.hpp>
#include <metl/hash.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

using test_string = metl::fixed_string<32>;

inline std::size_t fnv1a_cstr(const char* s) noexcept {
  std::size_t len = 0;
  while (s[len] != '\0') {
    ++len;
  }
  return metl::fnv1a(reinterpret_cast<const unsigned char*>(s), len);
}

inline bool cstr_equal(const char* a, const char* b) noexcept {
  std::size_t i = 0;
  while (a[i] != '\0' && b[i] != '\0') {
    if (a[i] != b[i])
      return false;
    ++i;
  }
  return a[i] == b[i];
}

// A hasher that may throw (it never does). The in-place rebuild then takes its
// guarded path, and without exceptions (METL_NO_EXCEPTIONS) a direct one.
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

inline bool operator==(const over_aligned& a, const over_aligned& b) noexcept {
  return a.value == b.value;
}
struct over_aligned_hash {
  std::size_t operator()(const over_aligned& o) const noexcept { return static_cast<std::size_t>(o.value); }
};

struct may_throw_hash {
  std::size_t operator()(int key) const noexcept(false) { return static_cast<std::size_t>(key); }
};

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

  friend bool operator==(const tracker& lhs, const tracker& rhs) { return lhs.value == rhs.value; }

  int value;
};

struct tracker_hash {
  std::size_t operator()(const tracker& value) const noexcept {
    return static_cast<std::size_t>(value.value);
  }
};

int tracker::constructions = 0;
int tracker::destructions = 0;

struct string_hash {
  using is_transparent = void;

  std::size_t operator()(const test_string& s) const noexcept {
    return metl::fnv1a(reinterpret_cast<const unsigned char*>(s.data()), s.size());
  }
  std::size_t operator()(const char* s) const noexcept { return fnv1a_cstr(s); }
};

struct string_equal {
  using is_transparent = void;

  bool operator()(const test_string& a, const test_string& b) const noexcept { return a == b; }
  bool operator()(const test_string& a, const char* b) const noexcept { return cstr_equal(a.c_str(), b); }
  bool operator()(const char* a, const test_string& b) const noexcept { return cstr_equal(a, b.c_str()); }
};

int g_moves = 0;

// A move that may throw (it never does here), so the set must not run its
// in-place rebuild: a throw half way would leave the table unrecoverable.
struct throwing_move_key {
  int key;
  explicit throwing_move_key(int k) noexcept : key(k) {}
  throwing_move_key(const throwing_move_key&) = default;
  // NOLINTNEXTLINE(performance-noexcept-move-constructor): the point of the type
  throwing_move_key(throwing_move_key&& other) noexcept(false) : key(other.key) { ++g_moves; }
  throwing_move_key& operator=(const throwing_move_key&) = default;
  throwing_move_key& operator=(throwing_move_key&&) = default;
  ~throwing_move_key() = default;
  bool operator==(const throwing_move_key& other) const noexcept { return key == other.key; }
};

struct throwing_move_key_hash {
  std::size_t operator()(const throwing_move_key& k) const noexcept {
    return static_cast<std::size_t>(k.key);
  }
};

}  // namespace

int main() {
  metl::static_unordered_set<int, 4> set;
  if (!set.empty() || set.capacity() != 4) {
    return 1;
  }

  if (!set.try_emplace(1).second || !set.try_emplace(5).second || !set.try_emplace(9).second) {
    return 2;
  }

  if (set.size() != 3 || !set.contains(5) || set.contains(2)) {
    return 3;
  }

  const auto found = set.find(9);
  if (found == set.end() || *found != 9) {
    return 4;
  }

  auto found_it = set.find(5);
  if (found_it == set.end() || *found_it != 5) {
    return 5;
  }

  if (set.try_emplace(5).second) {
    return 6;
  }

  if (!set.erase(5) || set.contains(5)) {
    return 7;
  }

  if (!set.try_emplace(13).second || !set.contains(13)) {
    return 8;
  }

  int sum = 0;
  int count = 0;
  for (int value : set) {
    sum += value;
    ++count;
  }

  if (count != 3 || sum != 23) {
    return 9;
  }

  if (set.erase(42)) {
    return 10;
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::static_unordered_set<tracker, 2, tracker_hash> tracked;
    tracked.emplace(tracker(10));
    tracked.emplace(tracker(20));

    if (!tracked.full() || tracked.try_emplace(tracker(30)).second) {
      return 11;
    }

    tracked.clear();
  }

  if (tracker::constructions != tracker::destructions) {
    return 12;
  }

  // -------- Extended tests --------

  // 13: bucket_count must be a power of two and at least Capacity * 2.
  {
    using s4 = metl::static_unordered_set<int, 4>;
    static_assert(s4::bucket_count == 8, "bucket_count for Capacity=4 should be 8");
    static_assert((s4::bucket_count & (s4::bucket_count - 1)) == 0, "must be pow2");

    using s3 = metl::static_unordered_set<int, 3>;
    static_assert(s3::bucket_count == 8, "bucket_count for Capacity=3 should ceil to 8");
  }

  // 14: find_iter is an STL-compatible alias for find_iterator.
  {
    metl::static_unordered_set<int, 4> s;
    if (!s.try_emplace(7).second || !s.try_emplace(11).second) {
      return 21;
    }
    auto it = s.find(11);
    if (it == s.end() || *it != 11) {
      return 14;
    }
    if (s.find(99) != s.end()) {
      return 14;
    }
    const auto& cs = s;
    if (cs.find(11) == cs.end() || cs.find(99) != cs.end()) {
      return 14;
    }
  }

  // 15: Heterogeneous lookup.
  {
    metl::static_unordered_set<test_string, 8, string_hash, string_equal> s;
    if (!s.try_emplace(test_string("alpha")).second || !s.try_emplace(test_string("beta")).second) {
      return 19;
    }

    const char* lookup = "alpha";
    if (!s.contains(lookup)) {
      return 15;
    }
    if (!s.contains(lookup)) {
      return 15;
    }

    auto it = s.find(static_cast<const char*>("beta"));
    if (it == s.end() || !cstr_equal(it->c_str(), "beta")) {
      return 15;
    }
    const auto& cs = s;
    if (cs.find(static_cast<const char*>("beta")) == cs.end() ||
        cs.find(static_cast<const char*>("gamma")) != cs.end()) {
      return 15;
    }

    if (!s.erase(static_cast<const char*>("alpha")) || s.contains(test_string("alpha"))) {
      return 15;
    }
  }

  // 16: Power-of-2 probing with colliding identity hash.
  {
    struct identity_hash {
      std::size_t operator()(int v) const noexcept { return static_cast<std::size_t>(v); }
    };
    metl::static_unordered_set<int, 4, identity_hash> s;
    // bucket_count == 8: multiples of it, which the identity hash alone would
    // all start at bucket 0. After hash_mix most still collide (0, 8 and 24 in
    // bucket 0 with a 64-bit size_t; 16 starts at bucket 5).
    if (!s.try_emplace(0).second || !s.try_emplace(8).second || !s.try_emplace(16).second ||
        !s.try_emplace(24).second) {
      return 20;
    }
    if (s.size() != 4 || !s.full()) {
      return 16;
    }
    if (!s.contains(0) || !s.contains(8) || !s.contains(16) || !s.contains(24)) {
      return 16;
    }
    if (!s.erase(8) || !s.try_emplace(32).second || !s.contains(32)) {
      return 16;
    }
  }

  // 17: strided / power-of-two-aligned keys must all be findable under the default
  // (identity) hasher. Before mixing, multiples of bucket_count all land in bucket 0;
  // the guard is that insert and lookup apply the SAME mix, so every inserted key
  // remains retrievable regardless of distribution.
  {
    metl::static_unordered_set<int, 64> s;  // bucket_count == 128
    constexpr int stride = 128;
    for (int i = 0; i < 64; ++i) {
      if (!s.try_emplace(i * stride).second) {
        return 17;
      }
    }
    if (s.size() != 64 || !s.full()) {
      return 17;
    }
    for (int i = 0; i < 64; ++i) {
      if (!s.contains(i * stride)) {
        return 17;
      }
    }
    // A key that was never inserted must not be found.
    if (s.contains(64 * stride)) {
      return 17;
    }
    // Erase then reinsert to exercise tombstone-aware probing on the mixed buckets.
    if (!s.erase(10 * stride) || s.contains(10 * stride)) {
      return 17;
    }
    if (!s.try_emplace(10 * stride).second || !s.contains(10 * stride)) {
      return 17;
    }
  }

  // 18: churn stress — sustained erase+insert of ever-new keys must keep the set
  // correct while in-place tombstone reclamation rebuilds the table underneath.
  // An identity hash (mixed to the same bucket) maximizes probe clustering and
  // tombstone density, so this exercises repeated rehash_in_place() triggers.
  {
    struct identity_hash {
      std::size_t operator()(int v) const noexcept { return static_cast<std::size_t>(v); }
    };
    constexpr int window = 32;  // Capacity == 32, bucket_count == 64
    metl::static_unordered_set<int, window, identity_hash> s;

    for (int k = 0; k < window; ++k) {
      if (!s.try_emplace(k).second) {
        return 18;
      }
    }

    int base = 0;
    for (int round = 0; round < 5000; ++round) {
      const int evicted = base;
      const int inserted = base + window;

      if (!s.erase(evicted)) {
        return 18;
      }
      if (!s.try_emplace(inserted).second) {
        return 18;
      }
      ++base;

      // Size is stable and the just-evicted key is gone.
      if (s.size() != static_cast<std::size_t>(window) || s.contains(evicted)) {
        return 18;
      }
      // A key never inserted must remain absent (bounded negative lookup).
      if (s.contains(base + window)) {
        return 18;
      }
    }

    // Every currently-live key [base, base + window) must be findable.
    for (int k = base; k < base + window; ++k) {
      if (!s.contains(k)) {
        return 18;
      }
    }
    // And no straggler outside the live window survives.
    if (s.contains(base - 1) || s.contains(base + window)) {
      return 18;
    }
  }

  // emplace of a duplicate returns the stored element, as documented and as
  // static_unordered_map::emplace does. It used to
  // assert -- or, with asserts stripped, construct over the live element.
  {
    metl::static_unordered_set<int, 8> dup_set;
    const auto first = dup_set.emplace(5);
    const auto again = dup_set.emplace(5);
    if (!first.second || again.second || &*first.first != &*again.first || dup_set.size() != 1) {
      return 19;
    }
  }

  // A zero-capacity set finds nothing.
  {
    metl::static_unordered_set<int, 0> zero;
    if (zero.contains(3) || zero.contains(3)) {
      return 22;
    }
  }

  // Past the tombstone threshold a nothrow-movable key rebuilds the table,
  // which moves every live element; a key whose move may throw must not
  // (#770). The insert moves as many keys as the same insert into a set with
  // no tombstones.
  {
    using move_set = metl::static_unordered_set<throwing_move_key, 8, throwing_move_key_hash>;
    static_assert(!std::is_nothrow_move_constructible_v<throwing_move_key>, "the key's move may throw");
    static_assert(move_set::bucket_count / 8 < 4, "the erases below must pass the rebuild threshold");

    move_set fresh;
    for (int k = 4; k < 8; ++k) {
      if (!fresh.try_emplace(throwing_move_key(k)).second) {
        return 23;
      }
    }
    g_moves = 0;
    if (!fresh.try_emplace(throwing_move_key(100)).second) {
      return 24;
    }
    const int moves_without_tombstones = g_moves;

    move_set tombstoned;
    for (int k = 0; k < 8; ++k) {
      if (!tombstoned.try_emplace(throwing_move_key(k)).second) {
        return 25;
      }
    }
    for (int k = 0; k < 4; ++k) {
      if (!tombstoned.erase(throwing_move_key(k))) {
        return 26;
      }
    }
    g_moves = 0;
    if (!tombstoned.try_emplace(throwing_move_key(100)).second || g_moves != moves_without_tombstones ||
        tombstoned.size() != 5) {
      return 27;
    }
    for (int k = 4; k < 8; ++k) {
      if (!tombstoned.contains(throwing_move_key(k))) {
        return 28;
      }
    }
  }

  // Iterators of two sets never compare equal: same keys, same slots, so only
  // the container tells them apart.
  {
    metl::static_unordered_set<int, 8> a;
    metl::static_unordered_set<int, 8> b;
    for (int k = 1; k <= 3; ++k) {
      if (!a.try_emplace(k).second || !b.try_emplace(k).second) {
        return 29;
      }
    }
    if (!(a.begin() == a.begin()) || a.begin() == b.begin() || a.end() == b.end() || a.find(2) == b.find(2) ||
        !(a.begin() != b.begin())) {
      return 30;
    }
  }

  // A rebuild with a hasher that may throw places every key where a lookup finds
  // it (#770): six tombstones of sixteen slots make the next new key rebuild.
  {
    static_assert(!noexcept(may_throw_hash{}(0)));
    metl::static_unordered_set<int, 16, may_throw_hash> s;
    for (int k = 0; k < 12; ++k) {
      if (!s.try_emplace(k).second) {
        return 31;
      }
    }
    for (int k = 0; k < 6; ++k) {
      if (s.erase(k) != 1u) {
        return 32;
      }
    }
    if (!s.try_emplace(100).second || s.size() != 7u || s.contains(0) || !s.contains(100)) {
      return 33;
    }
    for (int k = 6; k < 12; ++k) {
      if (!s.contains(k)) {
        return 34;
      }
    }
  }

  // Over-aligned keys start on their alignment in every slot (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::static_unordered_set<over_aligned, 4, over_aligned_hash> s;
    for (int k = 0; k < 4; ++k) {
      if (!s.try_emplace(over_aligned{k, {}}).second) {
        return 35;
      }
    }
    for (const over_aligned& e : s) {
      if (!on_64(&e)) {
        return 36;
      }
    }
  }

  return 0;
}
