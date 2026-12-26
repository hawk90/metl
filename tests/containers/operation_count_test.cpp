// Counts the comparisons a lookup actually performs, and holds them to the
// bound the header promises. Also counts what erase_if asks its predicate and
// how it moves elements (#874).
//
// WHY. flat_map's and flat_set's progress-guarantee tables state an exact
// figure: "wait-free, floor(log2(Capacity)) + 2 comparisons". A container whose
// binary search was replaced by a linear scan would keep every other property
// this repository checks: same results, same sizes, same `.text` budget within
// tolerance, same everything the fuzz harnesses look at. The cost would be
// visible only in a number no test computed.
//
// This is the complement to tools/check_instructions.py, not a duplicate of it.
// That gate counts x86 instructions on the CI host, so it sees the whole cost
// including code generation, and it cannot run on the target. This one counts
// COMPARISONS, which is a property of the algorithm rather than of any
// compiler -- so it is the same number on Cortex-M0 as on the runner, and it
// runs everywhere the test suite runs, QEMU included.
//
// The unordered containers' comparisons are counted in unordered_churn_test.cpp.

#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>

#include <metl/fixed_priority_queue.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

std::size_t g_comparisons = 0;

struct counting_less {
  bool operator()(std::uint32_t a, std::uint32_t b) const noexcept {
    ++g_comparisons;
    return a < b;
  }
};

constexpr std::size_t floor_log2(std::size_t value) noexcept {
  std::size_t result = 0;
  while (value > 1) {
    value >>= 1;
    ++result;
  }
  return result;
}

// The measured worst case is floor(log2(size)) + 2, and the two extra come from
// a place worth naming: `lower_bound` over n elements performs floor(log2(n))+1
// comparisons, and `find` then performs one more to decide whether what
// lower_bound landed on is actually the key.
constexpr std::size_t lookup_bound(std::size_t capacity) noexcept {
  return floor_log2(capacity) + 2;
}

// A binary search over 256 elements is ~10 comparisons; a linear scan is ~256.
// Anything at or above this is not a binary search any more, whatever it is
// called. Stated separately from the bound so a failure says WHICH claim broke.
//
// Only meaningful once the two are far apart: at Capacity 16 the bound is 6 and
// a quarter of the capacity is 4, so the test would fail on a perfectly correct
// binary search. Applied from 64 up, where the gap is at least 2x.
constexpr std::size_t linear_scan_smells_like(std::size_t capacity) noexcept {
  return capacity / 4;
}

constexpr bool linear_scan_check_is_meaningful(std::size_t capacity) noexcept {
  return capacity >= 64;
}

template <std::size_t Capacity>
void check_flat_map_lookup_bound() {
  metl::flat_map<std::uint32_t, std::uint32_t, Capacity, counting_less> map;
  for (std::uint32_t i = 0; i < Capacity; ++i) {
    CHECK(map.try_emplace(100u + (i * 2u), i).second);
  }
  CHECK_EQ(map.size(), Capacity);

  std::size_t worst = 0;
  std::size_t total = 0;
  // Every key from below the smallest to above the largest, so misses at both
  // ends are covered as well as hits and interior misses.
  for (std::uint32_t key = 0; key < 100u + (Capacity * 2u) + 4u; ++key) {
    g_comparisons = 0;
    (void)map.find(key);
    total += g_comparisons;
    if (g_comparisons > worst) {
      worst = g_comparisons;
    }
  }

  CHECK(worst <= lookup_bound(Capacity));
  if constexpr (linear_scan_check_is_meaningful(Capacity)) {
    CHECK(worst < linear_scan_smells_like(Capacity));
  }

  // The measurement must be real. If a future overload bypassed `Compare` --
  // a transparent-comparator path, say -- every count would be zero and the
  // bound above would pass without measuring anything.
  CHECK(worst > 0);
  CHECK(total > 0);
}

template <std::size_t Capacity>
void check_flat_set_lookup_bound() {
  metl::flat_set<std::uint32_t, Capacity, counting_less> set;
  for (std::uint32_t i = 0; i < Capacity; ++i) {
    CHECK(set.try_emplace(100u + (i * 2u)).second);
  }
  CHECK_EQ(set.size(), Capacity);

  std::size_t worst = 0;
  for (std::uint32_t key = 0; key < 100u + (Capacity * 2u) + 4u; ++key) {
    g_comparisons = 0;
    (void)set.find(key);
    if (g_comparisons > worst) {
      worst = g_comparisons;
    }
  }

  CHECK(worst <= lookup_bound(Capacity));
  if constexpr (linear_scan_check_is_meaningful(Capacity)) {
    CHECK(worst < linear_scan_smells_like(Capacity));
  }
  CHECK(worst > 0);
}

// --- erase_if ---------------------------------------------------------------
//
// The predicate runs once for each element, as std::erase_if does it. One with
// state (a counter, "drop every second one") gives a different result when an
// element is asked twice, and nothing else in the suite would show it: a pure
// predicate answers the same both times.

constexpr std::uint32_t erase_if_elements = 12;

// Keeps the odd values and counts how often each value was asked about.
struct counting_predicate {
  std::uint8_t* asked;

  bool operator()(std::uint32_t value) const {
    ++asked[value];
    return value % 2u == 0u;
  }
};

template <typename Erase>
void check_asked_once(Erase erase) {
  std::uint8_t asked[erase_if_elements] = {};
  const std::size_t removed = erase(counting_predicate{asked});
  CHECK_EQ(removed, std::size_t{erase_if_elements / 2});
  for (const std::uint8_t count : asked) {
    CHECK_EQ(int{count}, 1);
  }
}

void check_erase_if_asks_once() {
  check_asked_once([](counting_predicate pred) {
    metl::fixed_vector<std::uint32_t, erase_if_elements> v;
    for (std::uint32_t i = 0; i < erase_if_elements; ++i) {
      v.push_back(i);
    }
    return metl::erase_if(v, pred);
  });
  check_asked_once([](counting_predicate pred) {
    metl::fixed_priority_queue<std::uint32_t, erase_if_elements> q;
    for (std::uint32_t i = 0; i < erase_if_elements; ++i) {
      q.push(i);
    }
    return q.erase_if(pred);
  });
  check_asked_once([](counting_predicate pred) {
    metl::flat_set<std::uint32_t, erase_if_elements> s;
    for (std::uint32_t i = 0; i < erase_if_elements; ++i) {
      CHECK(s.try_emplace(i).second);
    }
    return metl::erase_if(s, pred);
  });
  check_asked_once([](counting_predicate pred) {
    metl::flat_map<std::uint32_t, int, erase_if_elements> m;
    for (std::uint32_t i = 0; i < erase_if_elements; ++i) {
      CHECK(m.try_emplace(i, 0).second);
    }
    return metl::erase_if(m, [pred](const auto& entry) { return pred(entry.key); });
  });
  check_asked_once([](counting_predicate pred) {
    metl::static_unordered_set<std::uint32_t, erase_if_elements> s;
    for (std::uint32_t i = 0; i < erase_if_elements; ++i) {
      CHECK(s.try_emplace(i).second);
    }
    return metl::erase_if(s, pred);
  });
  check_asked_once([](counting_predicate pred) {
    metl::static_unordered_map<std::uint32_t, int, erase_if_elements> m;
    for (std::uint32_t i = 0; i < erase_if_elements; ++i) {
      CHECK(m.try_emplace(i, 0).second);
    }
    return metl::erase_if(m, [pred](const auto& entry) { return pred(entry.key); });
  });
}

int g_self_moves = 0;

// Counts assignments from itself. An element type that empties its source, as
// many that own a resource do, would lose its value there.
struct self_move_counter {
  std::uint32_t value = 0;

  explicit self_move_counter(std::uint32_t v) : value(v) {}
  self_move_counter(self_move_counter&&) = default;
  self_move_counter& operator=(self_move_counter&& other) noexcept {
    if (this == &other) {
      ++g_self_moves;
    }
    value = other.value;
    return *this;
  }
  friend bool operator<(const self_move_counter& a, const self_move_counter& b) { return a.value < b.value; }
};

// Elements before the first removed one stay where they are: erase_if must not
// assign them to themselves.
void check_erase_if_does_not_self_move() {
  const auto is_last = [](const self_move_counter& e) { return e.value == 0; };

  g_self_moves = 0;
  metl::fixed_vector<self_move_counter, 6> v;
  metl::fixed_priority_queue<self_move_counter, 6> q;
  for (std::uint32_t i = 6; i > 0; --i) {
    v.emplace_back(i - 1);
    q.emplace(i - 1);  // falling values: each goes to the end of the heap array
  }
  CHECK_EQ(metl::erase_if(v, is_last), 1u);
  CHECK_EQ(g_self_moves, 0);
  CHECK_EQ(q.erase_if(is_last), 1u);
  CHECK_EQ(g_self_moves, 0);
  CHECK_EQ(q.top().value, 5u);
}

}  // namespace

int main() {
  // Powers of two and the values either side of one: the bound is stated in
  // terms of Capacity, and a binary search's behaviour at 255 / 256 / 257 is
  // where an off-by-one in the midpoint would show.
  check_flat_map_lookup_bound<16>();
  check_flat_map_lookup_bound<64>();
  check_flat_map_lookup_bound<255>();
  check_flat_map_lookup_bound<256>();
  check_flat_map_lookup_bound<257>();
  check_flat_map_lookup_bound<1024>();

  check_flat_set_lookup_bound<16>();
  check_flat_set_lookup_bound<256>();
  check_flat_set_lookup_bound<1024>();

  // A partly filled container costs less, not more: the bound is a function of
  // size(), and Capacity is only its worst case. Worth pinning because it is
  // the property that makes the Capacity bound a safe thing for a caller to
  // budget against.
  {
    metl::flat_map<std::uint32_t, std::uint32_t, 1024, counting_less> map;
    for (std::uint32_t i = 0; i < 16; ++i) {
      CHECK(map.try_emplace(i * 2u, i).second);
    }
    std::size_t worst = 0;
    for (std::uint32_t key = 0; key < 40u; ++key) {
      g_comparisons = 0;
      (void)map.find(key);
      if (g_comparisons > worst) {
        worst = g_comparisons;
      }
    }
    CHECK(worst <= lookup_bound(16));
    CHECK(worst < lookup_bound(1024));
  }

  check_erase_if_asks_once();
  check_erase_if_does_not_self_move();

  return metl_test::exit_code();
}
