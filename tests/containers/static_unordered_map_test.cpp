#include "metl_check.hpp"
#include "test_elements.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>

#include <metl/fixed_string.hpp>
#include <metl/hash.hpp>
#include <metl/static_unordered_map.hpp>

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

// A hasher that may throw (it never does), so lookups are not noexcept.
struct may_throw_hash {
  std::size_t operator()(int key) const noexcept(false) { return static_cast<std::size_t>(key); }
};

// A stateful hasher: each default-constructed instance gets its own id, and
// every call is counted against the id of the instance that made it. Copying
// the hasher copies the id, so the counts show whose hasher a map is using.
struct counting_hash {
  static int next_id;
  static int calls[4];

  counting_hash() noexcept : id(next_id++ % 4) {}

  std::size_t operator()(int key) const noexcept {
    ++calls[id];
    return static_cast<std::size_t>(key);
  }

  int id;
};

int counting_hash::next_id = 0;
int counting_hash::calls[4] = {};

using test_string = metl::fixed_string<32>;

// FNV-1a hash over a NUL-terminated byte range. Used for both fixed_string
// and const char* so that transparent lookup yields identical hashes.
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

using metl_test::tracker;

// Transparent hash + equality usable with both fixed_string and const char*.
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

}  // namespace

namespace {

// The value of `key`, or -1 when it is missing.
template <typename Map, typename Key>
int value_of(Map& map, const Key& key) {
  const auto found = map.find(key);
  return found != map.end() ? found->value : -1;
}

}  // namespace

int main() {
  metl::static_unordered_map<int, int, 4> map;
  CHECK(map.empty());
  CHECK_EQ(map.capacity(), 4u);

  CHECK(map.try_emplace(1, 10).second);
  CHECK(map.try_emplace(5, 50).second);
  CHECK(map.try_emplace(9, 90).second);

  CHECK_EQ(map.size(), 3u);
  CHECK(map.contains(5));
  CHECK(!map.contains(2));

  const auto found = map.find(9);
  if (CHECK(found != map.end())) {
    CHECK_EQ(found->value, 90);
  }

  CHECK(!map.try_emplace(5, 55).second);

  // An existing key is assigned, not inserted: {iterator to it, false}.
  const auto assigned = map.try_insert_or_assign(5, 55);
  CHECK(!assigned.second);
  CHECK(assigned.first != map.end());
  CHECK_EQ(value_of(map, 5), 55);

  CHECK(map.erase(5));
  CHECK(!map.contains(5));

  CHECK(map.try_emplace(13, 130).second);
  CHECK_EQ(value_of(map, 13), 130);

  int sum = 0;
  int count = 0;
  for (const auto& item : map) {
    sum += item.value;
    ++count;
  }

  CHECK_EQ(count, 3);
  CHECK_EQ(sum, 230);

  CHECK(!map.erase(42));
  CHECK_EQ(map.size(), 3u);

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::static_unordered_map<int, tracker, 2> tracked;
    tracked.emplace(1, tracker(10));
    tracked.emplace(2, tracker(20));

    CHECK(tracked.full());
    CHECK(!tracked.try_emplace(3, tracker(30)).second);

    tracked.clear();
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);

  // 13: bucket_count is Capacity rounded up to a power of two.
  {
    using map4 = metl::static_unordered_map<int, int, 4>;
    static_assert(map4::bucket_count == 4, "bucket_count for Capacity=4 should be 4");
    static_assert((map4::bucket_count & (map4::bucket_count - 1)) == 0, "must be pow2");

    using map3 = metl::static_unordered_map<int, int, 3>;
    static_assert(map3::bucket_count == 4, "bucket_count for Capacity=3 should ceil to 4");

    using map1 = metl::static_unordered_map<int, int, 1>;
    static_assert(map1::bucket_count == 1, "bucket_count for Capacity=1 should be 1");
  }

  // 14: operator[] inserts a default-constructed value if missing.
  {
    metl::static_unordered_map<int, int, 4> m;
    int& slot = m[7];
    CHECK_EQ(slot, 0);
    CHECK_EQ(m.size(), 1u);
    CHECK(m.contains(7));
    slot = 42;
    CHECK_EQ(value_of(m, 7), 42);

    // operator[] on existing key just returns the reference, no growth.
    int& again = m[7];
    CHECK_EQ(again, 42);
    CHECK_EQ(m.size(), 1u);
  }

  // 15: find returns an iterator, or end().
  {
    metl::static_unordered_map<int, int, 4> m;
    CHECK(m.try_emplace(1, 11).second);
    CHECK(m.try_emplace(2, 22).second);

    auto it = m.find(2);
    if (CHECK(it != m.end())) {
      CHECK_EQ(it->key, 2);
      CHECK_EQ(it->value, 22);
    }

    auto miss = m.find(99);
    CHECK(miss == m.end());

    const auto& cm = m;
    CHECK(cm.find(2) != cm.end());
    CHECK(cm.find(99) == cm.end());
  }

  // 16: Heterogeneous lookup with transparent hasher / equal_to.
  {
    metl::static_unordered_map<test_string, int, 8, string_hash, string_equal> m;
    CHECK(m.try_emplace(test_string("alpha"), 1).second);
    CHECK(m.try_emplace(test_string("beta"), 2).second);

    const char* lookup = "alpha";
    CHECK(m.contains(lookup));

    const auto found_het = m.find(lookup);
    if (CHECK(found_het != m.end())) {
      CHECK_EQ(found_het->value, 1);
    }

    auto it = m.find(static_cast<const char*>("beta"));
    if (CHECK(it != m.end())) {
      CHECK_EQ(it->value, 2);
    }
    const auto& cm = m;
    CHECK(cm.find(static_cast<const char*>("beta")) != cm.end());
    CHECK(cm.find(static_cast<const char*>("gamma")) == cm.end());

    CHECK(m.erase(static_cast<const char*>("alpha")));
    CHECK(!m.contains(test_string("alpha")));

    // Heterogeneous erase of a key that is not there reports false and leaves
    // the map alone -- including one that was there and is already gone.
    CHECK(!m.erase(static_cast<const char*>("gamma")));
    CHECK(!m.erase(static_cast<const char*>("alpha")));
    CHECK_EQ(m.size(), std::size_t{1});
    CHECK(m.contains(static_cast<const char*>("beta")));
  }

  // 17: keys that share a bucket, with an identity hash.
  {
    struct identity_hash {
      std::size_t operator()(int v) const noexcept { return static_cast<std::size_t>(v); }
    };
    metl::static_unordered_map<int, int, 4, identity_hash> m;
    // Multiples of 8, twice the bucket_count, which the identity hash alone would
    // all send to bucket 0. After hash_mix most still collide (0, 8 and 24 in
    // bucket 0 with a 64-bit size_t; 16 goes to bucket 1).
    CHECK(m.try_emplace(0, 100).second);
    CHECK(m.try_emplace(8, 108).second);
    CHECK(m.try_emplace(16, 116).second);
    CHECK(m.try_emplace(24, 124).second);
    CHECK_EQ(m.size(), 4u);
    CHECK(m.full());
    CHECK_EQ(value_of(m, 0), 100);
    CHECK_EQ(value_of(m, 8), 108);
    CHECK_EQ(value_of(m, 16), 116);
    CHECK_EQ(value_of(m, 24), 124);
    CHECK(m.erase(8));
    CHECK(m.try_emplace(32, 132).second);
    CHECK_EQ(value_of(m, 32), 132);
  }

  // 18: strided / power-of-two-aligned keys must all be findable under the default
  // (identity) hasher. Before mixing, keys that are multiples of bucket_count all
  // land in bucket 0; the guard is that insert and lookup apply the SAME mix, so
  // every inserted key is retrievable regardless of distribution.
  {
    metl::static_unordered_map<int, int, 64> m;  // bucket_count == 64
    constexpr int stride = 128;
    for (int i = 0; i < 64; ++i) {
      CHECK(m.try_emplace(i * stride, i).second);
    }
    CHECK_EQ(m.size(), 64u);
    CHECK(m.full());
    for (int i = 0; i < 64; ++i) {
      const auto v = m.find(i * stride);
      if (CHECK(v != m.end())) {
        CHECK_EQ(v->value, i);
      }
    }
    // A key that was never inserted must not be found.
    CHECK(!m.contains(64 * stride));
    // Erase then reinsert to use freed slots again on the mixed buckets.
    CHECK(m.erase(10 * stride));
    CHECK(!m.contains(10 * stride));
    CHECK(m.try_emplace(10 * stride, 999).second);
    CHECK_EQ(value_of(m, 10 * stride), 999);
  }

  // 19: churn stress — sustained erase+insert of ever-new keys must keep the map
  // correct and use every freed slot again.
  {
    struct identity_hash {
      std::size_t operator()(int v) const noexcept { return static_cast<std::size_t>(v); }
    };
    constexpr int window = 32;  // Capacity == bucket_count == 32
    metl::static_unordered_map<int, int, window, identity_hash> m;

    for (int k = 0; k < window; ++k) {
      CHECK(m.try_emplace(k, k * 7).second);
    }

    int base = 0;
    for (int round = 0; round < 5000; ++round) {
      const int evicted = base;
      const int inserted = base + window;

      CHECK(m.erase(evicted));
      CHECK(m.try_emplace(inserted, inserted * 7).second);
      ++base;

      // Size is stable and the just-evicted key is gone.
      CHECK_EQ(m.size(), static_cast<std::size_t>(window));
      CHECK(!m.contains(evicted));
      // A key never inserted must remain absent (bounded negative lookup).
      CHECK(!m.contains(base + window));
      if (metl_test::failure_count() != 0) {
        break;  // the later rounds would only repeat it, thousands of times
      }
    }

    // Every currently-live key [base, base + window) must be findable with its value.
    for (int k = base; k < base + window; ++k) {
      const auto v = m.find(k);
      if (CHECK(v != m.end())) {
        CHECK_EQ(v->value, k * 7);
      }
    }
    // And no straggler outside the live window survives.
    CHECK(!m.contains(base - 1));
    CHECK(!m.contains(base + window));
  }

  // Copy assignment carries the source's hasher across, as the copy
  // constructor does.
  {
    counting_hash::next_id = 0;
    metl::static_unordered_map<int, int, 4, counting_hash> source;  // hasher id 0
    metl::static_unordered_map<int, int, 4, counting_hash> target;  // hasher id 1
    CHECK(source.try_emplace(1, 10).second);
    CHECK(source.try_emplace(2, 20).second);
    target = source;
    counting_hash::calls[0] = 0;
    counting_hash::calls[1] = 0;
    CHECK(target.contains(2));
    CHECK_EQ(counting_hash::calls[0], 1);
    CHECK_EQ(counting_hash::calls[1], 0);

    const metl::static_unordered_map<int, int, 4, counting_hash> copied(source);
    counting_hash::calls[0] = 0;
    CHECK(copied.contains(1));
    CHECK_EQ(counting_hash::calls[0], 1);
  }

  // operator[] with an lvalue key takes the const key_type& overload: a miss
  // inserts a default value, a hit hands back the same stored value.
  {
    metl::static_unordered_map<int, int, 4> m;
    const int key = 7;
    int& slot = m[key];
    CHECK_EQ(slot, 0);
    CHECK_EQ(m.size(), 1u);
    slot = 42;
    int& again = m[key];
    CHECK(&again == &slot);
    CHECK_EQ(again, 42);
    CHECK_EQ(m.size(), 1u);
  }

  // Iterators of two maps never compare equal. The same keys land in the same
  // slots, so only the container tells the iterators apart.
  {
    metl::static_unordered_map<int, int, 8> a;
    metl::static_unordered_map<int, int, 8> b;
    for (int k = 1; k <= 3; ++k) {
      CHECK(a.try_emplace(k, k).second);
      CHECK(b.try_emplace(k, k).second);
    }
    CHECK(a.begin() == a.begin());
    CHECK(a.begin() != b.begin());
    CHECK(!(a.end() == b.end()));
    CHECK(!(a.find(2) == b.find(2)));
    CHECK(a.cbegin() != b.cbegin());
    CHECK(!(a.cend() == b.cend()));
  }

  // A hasher that may throw: the rest stays where a lookup finds it after half
  // the keys are erased and a new one is added (#770).
  {
    static_assert(!noexcept(may_throw_hash{}(0)));
    metl::static_unordered_map<int, int, 16, may_throw_hash> m;
    for (int k = 0; k < 12; ++k) {
      CHECK(m.try_emplace(k, k * 10).second);
    }
    for (int k = 0; k < 6; ++k) {
      CHECK(m.erase(k));
    }
    CHECK(m.try_emplace(100, 1000).second);
    CHECK_EQ(m.size(), 7u);
    for (int k = 6; k < 12; ++k) {
      const int* kept = m.find_value(k);
      CHECK(kept != nullptr);
      if (kept != nullptr) {
        CHECK_EQ(*kept, k * 10);
      }
    }
    const int* hundred = m.find_value(100);
    CHECK(hundred != nullptr);
    if (hundred != nullptr) {
      CHECK_EQ(*hundred, 1000);
    }
    CHECK(!m.contains(0));
  }

  // A zero-capacity map finds nothing.
  {
    metl::static_unordered_map<int, int, 0> zero;
    CHECK(!zero.contains(3));
    CHECK(!zero.contains(3));
  }

  // Over-aligned values start on their alignment in every slot (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::static_unordered_map<int, over_aligned, 4> m;
    for (int k = 0; k < 4; ++k) {
      CHECK(m.try_emplace(k, over_aligned{k, {}}).second);
    }
    for (const auto& entry : m) {
      CHECK(on_64(&entry.value));
    }
  }

  return metl_test::exit_code();
}
