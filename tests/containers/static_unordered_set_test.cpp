#include "metl_check.hpp"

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

// A hasher that may throw (it never does), so lookups are not noexcept.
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

// A move that may throw (it never does here) and is counted: inserting must move
// only the new key, also into a set that has erased some.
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
  CHECK(set.empty());
  CHECK_EQ(set.capacity(), 4u);

  CHECK(set.try_emplace(1).second);
  CHECK(set.try_emplace(5).second);
  CHECK(set.try_emplace(9).second);

  CHECK_EQ(set.size(), 3u);
  CHECK(set.contains(5));
  CHECK(!set.contains(2));

  const auto found = set.find(9);
  if (CHECK(found != set.end())) {
    CHECK_EQ(*found, 9);
  }

  auto found_it = set.find(5);
  if (CHECK(found_it != set.end())) {
    CHECK_EQ(*found_it, 5);
  }

  CHECK(!set.try_emplace(5).second);

  CHECK(set.erase(5));
  CHECK(!set.contains(5));

  CHECK(set.try_emplace(13).second);
  CHECK(set.contains(13));

  int sum = 0;
  int count = 0;
  for (int value : set) {
    sum += value;
    ++count;
  }

  CHECK_EQ(count, 3);
  CHECK_EQ(sum, 23);

  CHECK(!set.erase(42));

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::static_unordered_set<tracker, 2, tracker_hash> tracked;
    tracked.emplace(tracker(10));
    tracked.emplace(tracker(20));

    CHECK(tracked.full());
    CHECK(!tracked.try_emplace(tracker(30)).second);

    tracked.clear();
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);

  // 13: bucket_count is Capacity rounded up to a power of two.
  {
    using s4 = metl::static_unordered_set<int, 4>;
    static_assert(s4::bucket_count == 4, "bucket_count for Capacity=4 should be 4");
    static_assert((s4::bucket_count & (s4::bucket_count - 1)) == 0, "must be pow2");

    using s3 = metl::static_unordered_set<int, 3>;
    static_assert(s3::bucket_count == 4, "bucket_count for Capacity=3 should ceil to 4");
  }

  // 14: find returns an iterator, or end().
  {
    metl::static_unordered_set<int, 4> s;
    CHECK(s.try_emplace(7).second);
    CHECK(s.try_emplace(11).second);
    auto it = s.find(11);
    if (CHECK(it != s.end())) {
      CHECK_EQ(*it, 11);
    }
    CHECK(s.find(99) == s.end());
    const auto& cs = s;
    CHECK(cs.find(11) != cs.end());
    CHECK(cs.find(99) == cs.end());
  }

  // 15: Heterogeneous lookup.
  {
    metl::static_unordered_set<test_string, 8, string_hash, string_equal> s;
    CHECK(s.try_emplace(test_string("alpha")).second);
    CHECK(s.try_emplace(test_string("beta")).second);

    const char* lookup = "alpha";
    CHECK(s.contains(lookup));
    CHECK(s.contains(lookup));

    auto it = s.find(static_cast<const char*>("beta"));
    if (CHECK(it != s.end())) {
      CHECK(cstr_equal(it->c_str(), "beta"));
    }
    const auto& cs = s;
    CHECK(cs.find(static_cast<const char*>("beta")) != cs.end());
    CHECK(cs.find(static_cast<const char*>("gamma")) == cs.end());

    CHECK(s.erase(static_cast<const char*>("alpha")));
    CHECK(!s.contains(test_string("alpha")));
  }

  // 16: keys that share a bucket, with an identity hash.
  {
    struct identity_hash {
      std::size_t operator()(int v) const noexcept { return static_cast<std::size_t>(v); }
    };
    metl::static_unordered_set<int, 4, identity_hash> s;
    // Multiples of 8, twice the bucket_count, which the identity hash alone would
    // all send to bucket 0. After hash_mix most still collide (0, 8 and 24 in
    // bucket 0 with a 64-bit size_t; 16 goes to bucket 1).
    CHECK(s.try_emplace(0).second);
    CHECK(s.try_emplace(8).second);
    CHECK(s.try_emplace(16).second);
    CHECK(s.try_emplace(24).second);
    CHECK_EQ(s.size(), 4u);
    CHECK(s.full());
    CHECK(s.contains(0));
    CHECK(s.contains(8));
    CHECK(s.contains(16));
    CHECK(s.contains(24));
    CHECK(s.erase(8));
    CHECK(s.try_emplace(32).second);
    CHECK(s.contains(32));
  }

  // 17: strided / power-of-two-aligned keys must all be findable under the default
  // (identity) hasher. Before mixing, multiples of bucket_count all land in bucket 0;
  // the guard is that insert and lookup apply the SAME mix, so every inserted key
  // remains retrievable regardless of distribution.
  {
    metl::static_unordered_set<int, 64> s;  // bucket_count == 64
    constexpr int stride = 128;
    for (int i = 0; i < 64; ++i) {
      CHECK(s.try_emplace(i * stride).second);
    }
    CHECK_EQ(s.size(), 64u);
    CHECK(s.full());
    for (int i = 0; i < 64; ++i) {
      CHECK(s.contains(i * stride));
    }
    // A key that was never inserted must not be found.
    CHECK(!s.contains(64 * stride));
    // Erase then reinsert to use freed slots again on the mixed buckets.
    CHECK(s.erase(10 * stride));
    CHECK(!s.contains(10 * stride));
    CHECK(s.try_emplace(10 * stride).second);
    CHECK(s.contains(10 * stride));
  }

  // 18: churn stress — sustained erase+insert of ever-new keys must keep the set
  // correct and use every freed slot again.
  {
    struct identity_hash {
      std::size_t operator()(int v) const noexcept { return static_cast<std::size_t>(v); }
    };
    constexpr int window = 32;  // Capacity == bucket_count == 32
    metl::static_unordered_set<int, window, identity_hash> s;

    for (int k = 0; k < window; ++k) {
      CHECK(s.try_emplace(k).second);
    }

    int base = 0;
    for (int round = 0; round < 5000; ++round) {
      const int evicted = base;
      const int inserted = base + window;

      CHECK(s.erase(evicted));
      CHECK(s.try_emplace(inserted).second);
      ++base;

      // Size is stable and the just-evicted key is gone.
      CHECK_EQ(s.size(), static_cast<std::size_t>(window));
      CHECK(!s.contains(evicted));
      // A key never inserted must remain absent (bounded negative lookup).
      CHECK(!s.contains(base + window));
      if (metl_test::failure_count() != 0) {
        break;  // the later rounds would only repeat it, thousands of times
      }
    }

    // Every currently-live key [base, base + window) must be findable.
    for (int k = base; k < base + window; ++k) {
      CHECK(s.contains(k));
    }
    // And no straggler outside the live window survives.
    CHECK(!s.contains(base - 1));
    CHECK(!s.contains(base + window));
  }

  // emplace of a duplicate returns the stored element, as documented and as
  // static_unordered_map::emplace does.
  {
    metl::static_unordered_set<int, 8> dup_set;
    const auto first = dup_set.emplace(5);
    const auto again = dup_set.emplace(5);
    CHECK(first.second);
    CHECK(!again.second);
    CHECK_EQ(&*first.first, &*again.first);
    CHECK_EQ(dup_set.size(), 1u);
  }

  // A zero-capacity set finds nothing.
  {
    metl::static_unordered_set<int, 0> zero;
    CHECK(!zero.contains(3));
    CHECK(!zero.contains(3));
  }

  // A key whose move may throw: an insert after erases moves as many keys as
  // the same insert into a set nothing was erased from (#770).
  {
    using move_set = metl::static_unordered_set<throwing_move_key, 8, throwing_move_key_hash>;
    static_assert(!std::is_nothrow_move_constructible_v<throwing_move_key>, "the key's move may throw");

    move_set fresh;
    for (int k = 4; k < 8; ++k) {
      CHECK(fresh.try_emplace(throwing_move_key(k)).second);
    }
    g_moves = 0;
    CHECK(fresh.try_emplace(throwing_move_key(100)).second);
    const int moves_without_erases = g_moves;

    move_set reused;
    for (int k = 0; k < 8; ++k) {
      CHECK(reused.try_emplace(throwing_move_key(k)).second);
    }
    for (int k = 0; k < 4; ++k) {
      CHECK(reused.erase(throwing_move_key(k)));
    }
    g_moves = 0;
    CHECK(reused.try_emplace(throwing_move_key(100)).second);
    CHECK_EQ(g_moves, moves_without_erases);
    CHECK_EQ(reused.size(), 5u);
    for (int k = 4; k < 8; ++k) {
      CHECK(reused.contains(throwing_move_key(k)));
    }
  }

  // Iterators of two sets never compare equal: same keys, same slots, so only
  // the container tells them apart.
  {
    metl::static_unordered_set<int, 8> a;
    metl::static_unordered_set<int, 8> b;
    for (int k = 1; k <= 3; ++k) {
      CHECK(a.try_emplace(k).second);
      CHECK(b.try_emplace(k).second);
    }
    CHECK(a.begin() == a.begin());
    CHECK(!(a.begin() == b.begin()));
    CHECK(!(a.end() == b.end()));
    CHECK(!(a.find(2) == b.find(2)));
    CHECK(a.begin() != b.begin());
  }

  // A hasher that may throw: the rest stays where a lookup finds it after half
  // the keys are erased and a new one is added (#770).
  {
    static_assert(!noexcept(may_throw_hash{}(0)));
    metl::static_unordered_set<int, 16, may_throw_hash> s;
    for (int k = 0; k < 12; ++k) {
      CHECK(s.try_emplace(k).second);
    }
    for (int k = 0; k < 6; ++k) {
      CHECK(s.erase(k));
    }
    CHECK(s.try_emplace(100).second);
    CHECK_EQ(s.size(), 7u);
    CHECK(!s.contains(0));
    CHECK(s.contains(100));
    for (int k = 6; k < 12; ++k) {
      CHECK(s.contains(k));
    }
  }

  // Over-aligned keys start on their alignment in every slot (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::static_unordered_set<over_aligned, 4, over_aligned_hash> s;
    for (int k = 0; k < 4; ++k) {
      CHECK(s.try_emplace(over_aligned{k, {}}).second);
    }
    for (const over_aligned& e : s) {
      CHECK(on_64(&e));
    }
  }

  return metl_test::exit_code();
}
