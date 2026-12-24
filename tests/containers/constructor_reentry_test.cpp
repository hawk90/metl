// An element's constructor inserts into the container the element is being
// inserted into (#839). The container then has no room left, or has moved the
// position the outer insert found, so the outer insert must abort rather than
// write past the storage. Pinned at METL_HARDENING_NONE, the lowest level.
#undef METL_HARDENING
#undef METL_PROJECT_HARDENING
#define METL_HARDENING 0

#include "assert_trip.hpp"
#include "metl_check.hpp"

#include <cstddef>
#include <cstdlib>

#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

// Runs once, from the next constructor or copy that is told to call back.
void (*g_hook)() = nullptr;

void run_hook() {
  void (*const hook)() = g_hook;
  g_hook = nullptr;
  if (hook != nullptr) {
    hook();
  }
}

struct calls_back {
  int value;
};

struct element {
  int value;
  explicit element(int v) : value(v) {}
  explicit element(calls_back v) : value(v.value) { run_hook(); }
  element(const element& other) : value(other.value) { run_hook(); }
  element(element&&) = default;
  element& operator=(const element&) = default;
  element& operator=(element&&) = default;
  ~element() = default;
  friend bool operator<(const element& a, const element& b) { return a.value < b.value; }
  friend bool operator==(const element& a, const element& b) { return a.value == b.value; }
};

struct hash_element {
  std::size_t operator()(const element& e) const noexcept { return static_cast<std::size_t>(e.value); }
};

// Stops the test when nothing trips: the container is corrupted by then, and
// using or destroying it may never return.
template <typename Operation>
void must_trip(Operation operation) {
  const bool tripped = metl_test::trips(operation);
  CHECK(tripped);
  if (!tripped) {
    std::abort();
  }
}

// Static: a trip longjmps out, which leaves a changed local indeterminate.
// Room for one more element than each outer insert starts with, so the nested
// one fills the container; and for three more, so only the position is stale.
template <std::size_t Capacity>
void vector_case() {
  static metl::fixed_vector<element, Capacity> v;
  v.emplace_back(5);
  g_hook = [] { v.emplace_back(7); };
  must_trip([] { v.emplace(v.begin(), calls_back{1}); });
  CHECK_EQ(v.size(), std::size_t{2});

  // At the end the slot is claimed first, so there the nested insert is fine.
  v.clear();
  g_hook = [] { v.emplace_back(7); };
  CHECK(!metl_test::trips([] { v.emplace(v.end(), calls_back{1}); }));
  CHECK_EQ(v.size(), std::size_t{2});
  CHECK_EQ(v[0].value, 1);
  CHECK_EQ(v[1].value, 7);

  // A constructor that removes: the shift would start from size() - 1.
  v.pop_back();
  g_hook = [] { v.clear(); };
  must_trip([] { v.emplace(v.begin(), calls_back{1}); });
  CHECK_EQ(v.size(), std::size_t{0});
}

template <typename Map>
void map_case() {
  static Map m;
  CHECK(m.try_emplace(5, 5).second);
  g_hook = [] { CHECK(m.try_emplace(7, 7).second); };
  must_trip([] { (void)m.try_emplace(1, calls_back{1}); });
  CHECK_EQ(m.size(), std::size_t{2});
  CHECK(m.contains(5));
  CHECK(m.contains(7));
}

template <typename Set>
void set_case() {
  static Set s;
  static const element key(1);
  CHECK(s.try_emplace(element(5)).second);
  g_hook = [] { CHECK(s.try_emplace(element(7)).second); };
  must_trip([] { (void)s.try_emplace(key); });
  CHECK_EQ(s.size(), std::size_t{2});
}

}  // namespace

int main() {
  vector_case<2>();
  vector_case<4>();
  map_case<metl::flat_map<int, element, 2>>();
  map_case<metl::flat_map<int, element, 4>>();
  map_case<metl::static_unordered_map<int, element, 2>>();
  map_case<metl::static_unordered_map<int, element, 4>>();
  set_case<metl::flat_set<element, 2>>();
  set_case<metl::flat_set<element, 4>>();
  set_case<metl::static_unordered_set<element, 2, hash_element>>();
  set_case<metl::static_unordered_set<element, 4, hash_element>>();
  return metl_test::exit_code();
}
