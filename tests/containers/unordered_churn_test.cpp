// What static_unordered_map and static_unordered_set promise about elements
// that stay, however much is inserted and erased around them (#699):
//
//   - no insert and no erase moves another element, so pointers and iterators
//     to it stay good;
//   - erasing leaves nothing behind, so a lookup compares no more keys after a
//     long churn than in a container just filled;
//   - every slot an erase frees is used again.
//
// Until #699 erasing left tombstones, and now and then an insert rebuilt the
// table, moving every element. A container that did so again would still be
// correct, and no other test would say a word: only the moves and the
// comparisons counted here show it. They are counts, not durations, so nothing
// here is flaky.

#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

std::size_t g_moves = 0;
std::size_t g_comparisons = 0;

struct counted_key {
  std::uint32_t value;

  explicit counted_key(std::uint32_t v) noexcept : value(v) {}
  counted_key(const counted_key& other) noexcept : value(other.value) { ++g_moves; }
  counted_key(counted_key&& other) noexcept : value(other.value) { ++g_moves; }
  counted_key& operator=(const counted_key&) = delete;
  counted_key& operator=(counted_key&&) = delete;
  ~counted_key() = default;
};

struct counted_hash {
  std::size_t operator()(const counted_key& key) const noexcept { return key.value; }
};
// Every key in one bucket and with one hash byte: a lookup of an absent key
// compares every element there is.
struct one_hash {
  std::size_t operator()(const counted_key&) const noexcept { return 0; }
};
struct counted_equal {
  bool operator()(const counted_key& a, const counted_key& b) const noexcept {
    ++g_comparisons;
    return a.value == b.value;
  }
};

constexpr std::size_t kCapacity = 32;

template <typename Hash>
using set_of = metl::static_unordered_set<counted_key, kCapacity, Hash, counted_equal>;
template <typename Hash>
using map_of = metl::static_unordered_map<counted_key, std::uint32_t, kCapacity, Hash, counted_equal>;

template <typename C>
bool add(C& c, std::uint32_t k) {
  if constexpr (std::is_same_v<typename C::value_type, counted_key>) {
    return c.try_emplace(counted_key(k)).second;
  } else {
    return c.try_emplace(counted_key(k), k).second;
  }
}

std::uint32_t id_of(const counted_key& key) {
  return key.value;
}
template <typename Entry>
std::uint32_t id_of(const Entry& entry) {
  return entry.key.value;
}

// Keeps every fourth key of a full container and churns the rest.
template <typename C>
void the_rest_stays_put() {
  C c;
  for (std::uint32_t k = 0; k < kCapacity; ++k) {
    CHECK(add(c, k));
  }
  CHECK(c.full());
  const void* where[kCapacity] = {};
  for (std::uint32_t k = 0; k < kCapacity; k += 4) {
    where[k] = &*c.find(counted_key(k));
  }

  std::uint32_t next = kCapacity;
  std::uint32_t oldest[kCapacity] = {};
  for (std::uint32_t k = 0; k < kCapacity; ++k) {
    oldest[k] = k;
  }
  for (int round = 0; round < 20; ++round) {
    for (std::uint32_t k = 0; k < kCapacity; ++k) {
      if (k % 4 == 0) {
        continue;
      }
      const counted_key gone(oldest[k]);
      std::size_t before = g_moves;
      CHECK(c.erase(gone));
      CHECK_EQ(g_moves, before);

      before = g_moves;
      CHECK(add(c, next));            // full otherwise: the freed slot is used again
      CHECK_EQ(g_moves, before + 1);  // the new key into its slot, nothing else
      oldest[k] = next++;
    }
  }

  CHECK(c.full());
  for (std::uint32_t k = 0; k < kCapacity; ++k) {
    const auto found = c.find(counted_key(oldest[k]));
    if (CHECK(found != c.end())) {
      CHECK_EQ(id_of(*found), oldest[k]);
      CHECK(where[k] == nullptr || where[k] == &*found);
    }
  }
}

template <typename C>
std::size_t comparisons_of_a_miss(const C& c) {
  g_comparisons = 0;
  CHECK(!c.contains(counted_key(1000000)));
  return g_comparisons;
}

template <typename C>
void a_miss_costs_the_same_after_churn() {
  C c;
  for (std::uint32_t k = 0; k < 5; ++k) {
    CHECK(add(c, k));
  }
  CHECK_EQ(comparisons_of_a_miss(c), 5u);  // the count sees every element
  for (std::uint32_t k = 5; k < 500; ++k) {
    CHECK(add(c, k));
    CHECK(c.erase(counted_key(k - 5)));
  }
  CHECK_EQ(c.size(), 5u);
  CHECK_EQ(comparisons_of_a_miss(c), 5u);
  c.clear();
  CHECK_EQ(comparisons_of_a_miss(c), 0u);
}

// Erases by iterator from the front, the middle and the back of one chain.
template <typename C>
void erase_by_iterator_anywhere_in_a_chain() {
  for (std::uint32_t gone = 0; gone < 5; ++gone) {
    C c;
    for (std::uint32_t k = 0; k < 5; ++k) {
      CHECK(add(c, k));
    }
    (void)c.erase(c.find(counted_key(gone)));
    CHECK_EQ(c.size(), 4u);
    for (std::uint32_t k = 0; k < 5; ++k) {
      CHECK_EQ(c.contains(counted_key(k)), k != gone);
    }
  }
}

}  // namespace

int main() {
  the_rest_stays_put<set_of<counted_hash>>();
  the_rest_stays_put<map_of<counted_hash>>();
  the_rest_stays_put<set_of<one_hash>>();
  the_rest_stays_put<map_of<one_hash>>();
  a_miss_costs_the_same_after_churn<set_of<one_hash>>();
  a_miss_costs_the_same_after_churn<map_of<one_hash>>();
  erase_by_iterator_anywhere_in_a_chain<set_of<one_hash>>();
  erase_by_iterator_anywhere_in_a_chain<map_of<one_hash>>();
  return metl_test::exit_code();
}
