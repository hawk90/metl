// Associative containers and vocabulary types when an element's destructor
// calls back into the object that holds it.
//
// Removal ran ~T() first and updated size, slot state or the engaged flag
// afterwards. A destructor that unregistered itself (erase by its own key)
// therefore found itself still present and was destroyed twice, and one that
// asked "am I still here?" was told yes. Removal now commits first and destroys
// after. (The sequence containers are in sequence_reentrancy_test.cpp.)

#include "metl_check.hpp"

#include <cstddef>
#include <functional>

#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/optional.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

constexpr int kIds = 8;
int g_destroyed[kIds] = {};

void reset_counts() {
  for (int& count : g_destroyed) {
    count = 0;
  }
}

// Counts its own destruction and then runs `on_destroy`. A moved-from shell is
// disarmed, so relocation inside a container does not count.
struct tracked {
  int id = 0;
  bool armed = false;
  void (*on_destroy)(int id) = nullptr;

  tracked() = default;
  tracked(int i, void (*hook)(int)) : id(i), armed(true), on_destroy(hook) {}
  tracked(tracked&& other) noexcept : id(other.id), armed(other.armed), on_destroy(other.on_destroy) {
    other.armed = false;
  }
  tracked& operator=(tracked&& other) noexcept {
    id = other.id;
    armed = other.armed;
    on_destroy = other.on_destroy;
    other.armed = false;
    return *this;
  }
  tracked(const tracked&) = delete;
  tracked& operator=(const tracked&) = delete;
  ~tracked() {
    if (armed) {
      armed = false;
      ++g_destroyed[id];
      if (on_destroy != nullptr) {
        on_destroy(id);
      }
    }
  }
  friend bool operator<(const tracked& lhs, const tracked& rhs) { return lhs.id < rhs.id; }
  friend bool operator==(const tracked& lhs, const tracked& rhs) { return lhs.id == rhs.id; }
};

// An unarmed key, for erasing a set element by value without counting.
tracked key(int id) {
  tracked probe;
  probe.id = id;
  return probe;
}

struct tracked_hash {
  std::size_t operator()(const tracked& t) const noexcept { return std::hash<int>{}(t.id); }
};

// --- flat_map ------------------------------------------------------------------

metl::flat_map<int, tracked, 4>& fmap() {
  static metl::flat_map<int, tracked, 4> m;
  return m;
}

void flat_map_unregisters() {
  reset_counts();
  auto& m = fmap();
  m.clear();
  const auto erase_self = [](int id) { (void)fmap().erase(id); };
  m.emplace(1, tracked(1, erase_self));
  m.emplace(2, tracked(2, erase_self));
  m.emplace(3, tracked(3, erase_self));

  CHECK(m.erase(2));
  CHECK_EQ(g_destroyed[2], 1);  // not twice
  CHECK_EQ(m.size(), 2u);
  CHECK(m.contains(1));
  CHECK(m.contains(3));

  m.clear();
  CHECK_EQ(g_destroyed[1], 1);
  CHECK_EQ(g_destroyed[3], 1);
  CHECK_EQ(m.size(), 0u);
}

// erase(iterator) returns the position after the erased element, but never past
// end(): here the erased element's destructor erases every other element, so
// the container is empty and its old position is beyond the new end (#770).
void flat_map_erase_iterator_stays_in_range() {
  reset_counts();
  auto& m = fmap();
  m.clear();
  const auto erase_rest = [](int) {
    (void)fmap().erase(1);
    (void)fmap().erase(3);
    (void)fmap().erase(4);
  };
  m.emplace(1, tracked(1, nullptr));
  m.emplace(2, tracked(2, erase_rest));
  m.emplace(3, tracked(3, nullptr));
  m.emplace(4, tracked(4, nullptr));

  const auto next = m.erase(m.find(2));
  CHECK_EQ(m.size(), 0u);
  CHECK(next == m.end());
  CHECK_EQ(g_destroyed[1] + g_destroyed[2] + g_destroyed[3] + g_destroyed[4], 4);
}

// --- flat_set ------------------------------------------------------------------

metl::flat_set<tracked, 4>& fset() {
  static metl::flat_set<tracked, 4> s;
  return s;
}

void flat_set_unregisters() {
  reset_counts();
  auto& s = fset();
  s.clear();
  const auto erase_self = [](int id) { (void)fset().erase(key(id)); };
  s.emplace(tracked(4, erase_self));
  s.emplace(tracked(5, erase_self));
  CHECK(s.erase(key(4)));
  CHECK_EQ(g_destroyed[4], 1);  // not twice
  CHECK_EQ(s.size(), 1u);
  s.clear();
  CHECK_EQ(g_destroyed[5], 1);
  CHECK_EQ(s.size(), 0u);
}

// As flat_map_erase_iterator_stays_in_range.
void flat_set_erase_iterator_stays_in_range() {
  reset_counts();
  auto& s = fset();
  s.clear();
  const auto erase_rest = [](int) {
    (void)fset().erase(key(1));
    (void)fset().erase(key(3));
    (void)fset().erase(key(4));
  };
  s.emplace(tracked(1, nullptr));
  s.emplace(tracked(2, erase_rest));
  s.emplace(tracked(3, nullptr));
  s.emplace(tracked(4, nullptr));

  const auto next = s.erase(s.find(key(2)));
  CHECK_EQ(s.size(), 0u);
  CHECK(next == s.end());
  CHECK_EQ(g_destroyed[1] + g_destroyed[2] + g_destroyed[3] + g_destroyed[4], 4);
}

// --- static_unordered_map / static_unordered_set -------------------------------

metl::static_unordered_map<int, tracked, 8>& umap() {
  static metl::static_unordered_map<int, tracked, 8> m;
  return m;
}

void unordered_map_unregisters() {
  reset_counts();
  auto& m = umap();
  m.clear();
  const auto erase_self = [](int id) { (void)umap().erase(id); };
  m.emplace(1, tracked(1, erase_self));
  m.emplace(2, tracked(2, erase_self));

  CHECK(m.erase(1));
  CHECK_EQ(g_destroyed[1], 1);
  CHECK_EQ(m.size(), 1u);
  CHECK(m.contains(2));

  m.clear();
  CHECK_EQ(g_destroyed[2], 1);
  CHECK_EQ(m.size(), 0u);
}

metl::static_unordered_set<tracked, 8, tracked_hash>& uset() {
  static metl::static_unordered_set<tracked, 8, tracked_hash> s;
  return s;
}

void unordered_set_unregisters() {
  reset_counts();
  auto& s = uset();
  s.clear();
  const auto erase_self = [](int id) { (void)uset().erase(key(id)); };
  s.emplace(tracked(6, erase_self));
  s.emplace(tracked(7, erase_self));
  CHECK(s.erase(key(6)));
  CHECK_EQ(g_destroyed[6], 1);
  CHECK_EQ(s.size(), 1u);
  s.clear();
  CHECK_EQ(g_destroyed[7], 1);
  CHECK_EQ(s.size(), 0u);
}

// Every key in one bucket, so all elements are in one chain.
int g_hash_calls = 0;
struct one_bucket_hash {
  std::size_t operator()(int) const noexcept {
    ++g_hash_calls;
    return 0;
  }
  std::size_t operator()(const tracked&) const noexcept {
    ++g_hash_calls;
    return 0;
  }
};

using one_bucket_map = metl::static_unordered_map<int, tracked, 4, one_bucket_hash>;
using one_bucket_set = metl::static_unordered_set<tracked, 4, one_bucket_hash>;
// In static storage, for the destructors to find.
metl::optional<one_bucket_map> g_map_slot;
metl::optional<one_bucket_set> g_set_slot;
one_bucket_map* g_map = nullptr;
one_bucket_set* g_set = nullptr;
int g_unreachable = 0;
int g_seen = 0;

// While the container empties itself, a destructor sees the elements still in
// it: what iteration shows, a lookup finds, and erase removes. Elements 1 and 3
// each erase the other, so whichever goes first finds the other still there.
void check_map_then_erase_other(int id) {
  for (const auto& item : *g_map) {
    ++g_seen;
    g_unreachable += g_map->contains(item.key) ? 0 : 1;
  }
  (void)g_map->erase(4 - id);
}
void check_set_then_erase_other(int id) {
  for (const auto& item : *g_set) {
    ++g_seen;
    g_unreachable += g_set->contains(item) ? 0 : 1;
  }
  (void)g_set->erase(key(4 - id));
}

// Fills the empty container and returns how often that hashed: once for each
// element, also after clear(), which leaves nothing behind.
int hashes_to_fill(one_bucket_map& m) {
  g_hash_calls = 0;
  for (int id = 1; id <= 4; ++id) {
    CHECK(m.emplace(id, tracked(id, nullptr)).second);
  }
  return g_hash_calls;
}
int hashes_to_fill(one_bucket_set& s) {
  g_hash_calls = 0;
  for (int id = 1; id <= 4; ++id) {
    CHECK(s.emplace(tracked(id, nullptr)).second);
  }
  return g_hash_calls;
}

void unordered_clear_leaves_nothing() {
  one_bucket_map m;
  const int fresh_map = hashes_to_fill(m);
  m.clear();
  CHECK_EQ(hashes_to_fill(m), fresh_map);

  one_bucket_set s;
  const int fresh_set = hashes_to_fill(s);
  s.clear();
  CHECK_EQ(hashes_to_fill(s), fresh_set);
}

void unordered_clear_keeps_the_rest_reachable() {
  for (const bool by_destructor : {false, true}) {
    reset_counts();
    g_unreachable = 0;
    g_seen = 0;
    {
      one_bucket_map& m = g_map_slot.emplace();
      g_map = &*g_map_slot;
      m.emplace(1, tracked(1, check_map_then_erase_other));
      m.emplace(2, tracked(2, nullptr));
      m.emplace(3, tracked(3, check_map_then_erase_other));
      if (!by_destructor) {
        m.clear();
        CHECK_EQ(m.size(), 0u);
        CHECK(m.begin() == m.end());
      }
      g_map_slot.reset();
    }
    CHECK(g_seen > 0);
    CHECK_EQ(g_unreachable, 0);
    CHECK_EQ(g_destroyed[1], 1);
    CHECK_EQ(g_destroyed[2], 1);
    CHECK_EQ(g_destroyed[3], 1);

    reset_counts();
    g_seen = 0;
    {
      one_bucket_set& s = g_set_slot.emplace();
      g_set = &*g_set_slot;
      s.emplace(tracked(1, check_set_then_erase_other));
      s.emplace(tracked(2, nullptr));
      s.emplace(tracked(3, check_set_then_erase_other));
      if (!by_destructor) {
        s.clear();
        CHECK_EQ(s.size(), 0u);
        CHECK(s.begin() == s.end());
      }
      g_set_slot.reset();
    }
    CHECK(g_seen > 0);
    CHECK_EQ(g_unreachable, 0);
    CHECK_EQ(g_destroyed[1], 1);
    CHECK_EQ(g_destroyed[2], 1);
    CHECK_EQ(g_destroyed[3], 1);
  }
}

// --- optional -------------------------------------------------------------------

metl::optional<tracked>& opt() {
  static metl::optional<tracked> o;
  return o;
}
bool g_still_engaged = false;

void optional_disengages_first() {
  reset_counts();
  opt().emplace(1, [](int) {
    g_still_engaged = opt().has_value();
    opt().reset();  // must be a no-op, not a second destruction
  });
  opt().reset();
  CHECK(!g_still_engaged);
  CHECK_EQ(g_destroyed[1], 1);
  CHECK(!opt().has_value());
}

// --- erase_if while a destructor erases an earlier element (#832) ---------------

void flat_map_erase_if_misses_nothing() {
  static metl::flat_map<int, tracked, kIds> m;
  reset_counts();
  for (int id = 1; id <= 5; ++id) {
    (void)m.try_emplace(id, tracked(id, [](int dying) {
                          if (dying == 3) {
                            m.erase(1);
                          }
                        }));
  }
  const std::size_t erased = metl::erase_if(m, [](const auto& entry) { return entry.key >= 3; });
  CHECK_EQ(erased, std::size_t{3});
  CHECK_EQ(m.size(), std::size_t{1});
  CHECK(m.contains(2));
  for (int id = 1; id <= 5; ++id) {
    CHECK_EQ(g_destroyed[id], id == 2 ? 0 : 1);
  }
}

void flat_set_erase_if_misses_nothing() {
  static metl::flat_set<tracked, kIds> s;
  reset_counts();
  for (int id = 1; id <= 5; ++id) {
    (void)s.emplace(tracked(id, [](int dying) {
      if (dying == 3) {
        s.erase(key(1));
      }
    }));
  }
  const std::size_t erased = metl::erase_if(s, [](const tracked& t) { return t.id >= 3; });
  CHECK_EQ(erased, std::size_t{3});
  CHECK_EQ(s.size(), std::size_t{1});
  CHECK(s.contains(key(2)));
  for (int id = 1; id <= 5; ++id) {
    CHECK_EQ(g_destroyed[id], id == 2 ? 0 : 1);
  }
}

}  // namespace

int main() {
  flat_map_erase_if_misses_nothing();
  flat_set_erase_if_misses_nothing();
  flat_map_unregisters();
  flat_map_erase_iterator_stays_in_range();
  flat_set_unregisters();
  flat_set_erase_iterator_stays_in_range();
  unordered_map_unregisters();
  unordered_set_unregisters();
  unordered_clear_keeps_the_rest_reachable();
  unordered_clear_leaves_nothing();
  optional_disengages_first();
  return metl_test::exit_code();
}
