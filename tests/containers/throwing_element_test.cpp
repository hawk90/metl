// Containers must stay memory-safe when an element's copy or move throws.
// Exceptions-enabled builds only: METL itself never
// throws, but a user's T may, and these paths used to
//
//   - leak every element already copied, when a copy or move CONSTRUCTOR of
//     the container threw part-way (the destructor never runs on an object
//     whose constructor did not finish);
//   - destroy a slot twice, when flat_map / flat_set's insert shifted elements
//     with construct-then-destroy and a move threw mid-shift.
//
// `armed` registers its own address while alive. A leak leaves an address
// registered; a double destroy is a destructor for an address that is not.
// (A magic field poisoned in the destructor does not work: that store is dead
// at the end of the lifetime and the optimiser removes it. And a plain live
// count can hide a leak and a double destroy that cancel out -- exactly what
// the old shift did.)

#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <utility>

#include <metl/detail/ring_core.hpp>
#include <metl/fixed_deque.hpp>
#include <metl/fixed_priority_queue.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/fsm.hpp>
#include <metl/lookup_table.hpp>
#include <metl/mpmc_queue.hpp>
#include <metl/ring_buffer.hpp>
#include <metl/spsc_queue.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

// Every case here throws; without exceptions there is nothing to run.
#if !METL_NO_EXCEPTIONS

namespace {

int g_live = 0;
int g_double_destroys = 0;
const void* g_registry[64] = {};

void enroll(const void* self) {
  for (auto& slot : g_registry) {
    if (slot == nullptr) {
      slot = self;
      ++g_live;
      return;
    }
  }
}

void retire(const void* self) {
  for (auto& slot : g_registry) {
    if (slot == self) {
      slot = nullptr;
      --g_live;
      return;
    }
  }
  ++g_double_destroys;  // destroying something that is not alive
}
int g_countdown = -1;  ///< throws when it reaches 0; negative = never
int g_moves = 0;       ///< move constructions of `armed`

void tick() {
  if (g_countdown > 0) {
    --g_countdown;
  } else if (g_countdown == 0) {
    g_countdown = -1;
    throw 42;
  }
}

// A move leaves this behind, as a real one leaves its source changed. A move
// that kept the source's value would hide a container that goes on using
// moved-from elements.
constexpr int kMovedFrom = -1;

struct armed {
  int value;

  explicit armed(int v = 0) : value(v) { enroll(this); }
  armed(const armed& o) : value(o.value) {
    tick();
    enroll(this);
  }
  armed(armed&& o) noexcept(false) : value(o.value) {
    tick();
    o.value = kMovedFrom;
    ++g_moves;
    enroll(this);
  }
  armed& operator=(const armed& o) {
    tick();
    value = o.value;
    return *this;
  }
  armed& operator=(armed&& o) noexcept(false) {
    tick();
    const int taken = o.value;
    o.value = kMovedFrom;
    value = taken;
    return *this;
  }
  ~armed() { retire(this); }
  bool operator<(const armed& o) const { return value < o.value; }
  bool operator==(const armed& o) const { return value == o.value; }
};

// Like `armed`, but its move can throw and it cannot be move-assigned, which
// sends flat_map / flat_set down their construct-and-destroy shift path.
struct pinned_armed {
  int value;

  explicit pinned_armed(int v = 0) : value(v) { enroll(this); }
  pinned_armed(const pinned_armed& o) : value(o.value) {
    tick();
    enroll(this);
  }
  pinned_armed(pinned_armed&& o) noexcept(false) : value(o.value) {
    tick();
    o.value = kMovedFrom;
    enroll(this);
  }
  pinned_armed& operator=(const pinned_armed&) = delete;
  pinned_armed& operator=(pinned_armed&&) = delete;
  ~pinned_armed() { retire(this); }
  bool operator<(const pinned_armed& o) const { return value < o.value; }
};

// A hasher that throws on demand through tick().
struct throwing_int_hash {
  std::size_t operator()(int k) const {
    tick();
    return static_cast<std::size_t>(k) * 2654435761u;
  }
};

// A key whose `<` is noexcept but not a scalar: std::less over it must keep the
// containers' lookups noexcept (detail::nothrow_call looks through std::less).
struct ranked {
  int rank;
  bool operator<(const ranked& o) const noexcept { return rank < o.rank; }
};

// Ordering for the priority-queue pop check: throws on demand through tick().
struct throwing_int_less {
  bool operator()(int a, int b) const {
    tick();
    return a < b;
  }
};

// Functors whose overloads differ in what they throw (#794). Every lookup calls
// the const overload on const arguments, and its noexcept must be about that
// call: asking about another one turned a throw into std::terminate.
bool g_overload_throws = false;
void overload_tick() {
  if (g_overload_throws) {
    throw 1;
  }
}
// The const call operator throws; the other one says it cannot.
struct const_call_throws {
  bool operator()(int a, int b) noexcept { return a < b; }
  bool operator()(int a, int b) const {
    overload_tick();
    return a < b;
  }
};
// The opposite: only the call operator no lookup uses can throw.
struct mutable_call_throws {
  bool operator()(int a, int b) {
    overload_tick();
    return a < b;
  }
  bool operator()(int a, int b) const noexcept { return a < b; }
};
// Only a call on non-const arguments throws.
struct mutable_args_throw {
  bool operator()(const int& a, const int& b) const noexcept { return a < b; }
  template <typename A, typename B>
  bool operator()(A& a, B& b) const {
    overload_tick();
    return a < b;
  }
};
struct const_hash_throws {
  std::size_t operator()(int k) noexcept { return static_cast<std::size_t>(k); }
  std::size_t operator()(int k) const {
    overload_tick();
    return static_cast<std::size_t>(k);
  }
};
struct const_equal_throws {
  bool operator()(int a, int b) noexcept { return a == b; }
  bool operator()(int a, int b) const {
    overload_tick();
    return a == b;
  }
};

// Runs `f` with the overloads armed; returns whether it threw.
template <typename F>
bool overload_threw(F f) {
  g_overload_throws = true;
  bool threw = false;
  try {
    f();
  } catch (int) {
    threw = true;
  }
  g_overload_throws = false;
  return threw;
}

// contains, find and erase of `c`, which holds the key 3: each is noexcept
// exactly when it cannot throw, and a throw reaches the caller.
template <typename C>
void lookups_match_noexcept(C& c, bool can_throw) {
  const C& cc = c;
  CHECK_EQ(noexcept(cc.contains(3)), !can_throw);
  CHECK_EQ(noexcept(c.find(3)), !can_throw);
  CHECK_EQ(noexcept(cc.find(3)), !can_throw);
  CHECK_EQ(noexcept(c.erase(3)), !can_throw);
  CHECK_EQ(overload_threw([&] { (void)cc.contains(3); }), can_throw);
  CHECK_EQ(overload_threw([&] { (void)c.find(3); }), can_throw);
  CHECK_EQ(overload_threw([&] { (void)cc.find(3); }), can_throw);
  CHECK_EQ(overload_threw([&] { (void)c.erase(3); }), can_throw);
  CHECK_EQ(c.size(), can_throw ? 1u : 0u);
}

template <typename Compare>
void flat_lookups_match_noexcept(bool can_throw) {
  metl::flat_set<int, 4, Compare> set;
  set.emplace(3);
  lookups_match_noexcept(set, can_throw);
  metl::flat_map<int, int, 4, Compare> map;
  map.emplace(3, 0);
  lookups_match_noexcept(map, can_throw);
}

template <typename Hash, typename Equal>
void hashed_lookups_match_noexcept() {
  metl::static_unordered_set<int, 4, Hash, Equal> set;
  set.emplace(3);
  lookups_match_noexcept(set, true);
  metl::static_unordered_map<int, int, 4, Hash, Equal> map;
  map.emplace(3, 0);
  lookups_match_noexcept(map, true);
}

void functor_overloads() {
  flat_lookups_match_noexcept<const_call_throws>(true);
  flat_lookups_match_noexcept<mutable_call_throws>(false);
  flat_lookups_match_noexcept<mutable_args_throw>(false);
  hashed_lookups_match_noexcept<const_hash_throws, std::equal_to<int>>();
  hashed_lookups_match_noexcept<std::hash<int>, const_equal_throws>();

  // The queue calls its comparator through a non-const object, on const elements.
  metl::fixed_priority_queue<int, 8, mutable_args_throw> queue;
  for (int i = 0; i < 6; ++i) {
    queue.push(i);
  }
  static_assert(noexcept(queue.pop()), "the overload pop() calls cannot throw");
  CHECK(!overload_threw([&] { queue.pop(); }));
  CHECK_EQ(queue.size(), 5u);
  CHECK_EQ(queue.top(), 4);
}

// Copy can throw; move cannot -- what the lock-free queues require of T.
struct copy_throws {
  int value = 0;
  copy_throws() = default;
  explicit copy_throws(int v) noexcept : value(v) {}
  copy_throws(const copy_throws& o) : value(o.value) { tick(); }
  copy_throws(copy_throws&&) noexcept = default;
  copy_throws& operator=(const copy_throws& o) {
    tick();
    value = o.value;
    return *this;
  }
  copy_throws& operator=(copy_throws&&) noexcept = default;
  ~copy_throws() = default;
  bool operator==(const copy_throws& o) const { return value == o.value; }
};

enum class fsm_state { idle, busy };
enum class fsm_event { go };
void throwing_action(fsm_state, fsm_event, fsm_state) {
  throw 42;
}

struct armed_hash {
  std::size_t operator()(const armed& a) const noexcept {
    return static_cast<std::size_t>(a.value) * 2654435761u;
  }
  std::size_t operator()(int v) const noexcept { return static_cast<std::size_t>(v) * 2654435761u; }
};

// Builds `source` with five elements, then copy- or move-constructs from it
// with the third element's copy throwing. Nothing may leak.
template <typename Container, typename Fill>
void check_constructor_throw(Fill fill) {
  for (int move = 0; move < 2; ++move) {
    g_live = 0;
    g_double_destroys = 0;
    {
      Container source;
      fill(source);
      const int before = g_live;
      g_countdown = 2;
      bool threw = false;
      try {
        if (move != 0) {
          Container target(static_cast<Container&&>(source));
          (void)target;
        } else {
          Container target(source);
          (void)target;
        }
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
      // The partly-built target released everything. A copy leaves the source
      // whole; a move may have emptied it (check_move_throw says which do).
      CHECK_EQ(g_live, move != 0 ? static_cast<int>(source.size()) : before);
    }
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }
}

// Like armed_hash, but a call can throw too: a move re-hashes each element, so
// the throw comes after earlier elements have left the source.
struct throwing_armed_hash {
  std::size_t operator()(const armed& a) const {
    tick();
    return armed_hash{}(a);
  }
};

// Whether the container still keeps the rule its elements are stored by.
template <typename Set>
bool keeps_its_rule(const Set& set) {
  std::size_t walked = 0;
  for (const auto& element : set) {
    ++walked;
    const auto found = set.find(element);
    if (found == set.end() || &*found != &element) {
      return false;  // unreachable, or a second element equal to an earlier one
    }
  }
  return walked == set.size();
}
template <std::size_t N>
bool keeps_its_rule(const metl::fixed_priority_queue<armed, N>& queue) {
  const auto heap = queue.as_span();
  for (std::size_t i = 1; i < heap.size(); ++i) {
    if (heap[(i - 1) / 2] < heap[i]) {
      return false;
    }
  }
  return true;
}

// Moves a container of five elements, by construction and by assignment, with
// the n-th operation throwing, for every n until the move gets through. The
// elements already moved out are no longer the ones the source was ordered or
// hashed by, so the source and an assigned target must both still keep their
// rule, leak nothing, and take new elements.
template <typename Container, typename Fill>
void check_move_throw(Fill fill) {
  for (int assign = 0; assign < 2; ++assign) {
    bool threw = true;
    int step = 0;
    for (; threw && step < 64; ++step) {
      threw = false;
      g_live = 0;
      g_double_destroys = 0;
      {
        Container source;
        Container target;
        fill(source);
        g_countdown = step;
        try {
          if (assign != 0) {
            target = static_cast<Container&&>(source);
          } else {
            const Container built(static_cast<Container&&>(source));
            CHECK_EQ(built.size(), 5u);
          }
        } catch (int) {
          threw = true;
        }
        g_countdown = -1;
        CHECK(keeps_its_rule(source));
        CHECK(keeps_its_rule(target));
        CHECK_EQ(g_live, static_cast<int>(source.size() + target.size()));
        source.clear();
        fill(source);
        CHECK_EQ(source.size(), 5u);
        CHECK(keeps_its_rule(source));
      }
      CHECK_EQ(g_live, 0);
      CHECK_EQ(g_double_destroys, 0);
    }
    CHECK(!threw);
    CHECK(step > 5);  // at least each of the five element moves threw once
  }
}

// Swaps a container of two elements with one of four, with the n-th move,
// assignment or copy of `armed` throwing, for every n until the swap gets
// through. Nothing may leak or be destroyed twice. A container whose order is
// an invariant (sorted, heap, hashed) must come out of a throw empty; the
// others keep whatever elements each holds.
template <typename Container, typename Fill>
void check_swap_throw(Fill fill, bool clears_on_throw) {
  for (int step = 0; step < 64; ++step) {
    g_live = 0;
    g_double_destroys = 0;
    bool threw = false;
    for (int direction = 0; direction < 2; ++direction) {
      {
        Container shorter;
        Container longer;
        fill(shorter, 0, 2);
        fill(longer, 10, 4);
        g_countdown = step;
        try {
          if (direction == 0) {
            shorter.swap(longer);
          } else {
            longer.swap(shorter);
          }
        } catch (int) {
          threw = true;
        }
        g_countdown = -1;
        if (threw && clears_on_throw) {
          CHECK(shorter.empty());
          CHECK(longer.empty());
        }
        if (!threw) {
          CHECK_EQ(shorter.size(), 4u);
          CHECK_EQ(longer.size(), 2u);
        }
      }
      CHECK_EQ(g_live, 0);
      CHECK_EQ(g_double_destroys, 0);
    }
    if (!threw) {
      return;
    }
  }
  CHECK(false);  // still throwing after 64 steps
}

// erase_if whose predicate throws at each of its calls in turn (#874). What it
// answered `true` for before that is gone, and every other element is still
// found: the predicate is asked and obeyed one element at a time.
template <typename C, typename Insert, typename KeyOf, typename Holds>
void check_erase_if_predicate_throw(Insert insert, KeyOf key_of, Holds holds) {
  constexpr int count = 6;
  g_live = 0;
  g_double_destroys = 0;
  for (int throw_at = 0; throw_at < count; ++throw_at) {
    C c;
    for (int key = 0; key < count; ++key) {
      insert(c, key);
    }
    bool erased[count] = {};
    std::size_t erased_count = 0;
    int calls = 0;
    bool threw = false;
    try {
      (void)metl::erase_if(c, [&](const auto& element) {
        if (calls == throw_at) {
          throw 42;
        }
        ++calls;
        const int key = key_of(element);
        if (key % 3 == 2) {
          return false;
        }
        erased[key] = true;
        ++erased_count;
        return true;
      });
    } catch (int) {
      threw = true;
    }
    CHECK(threw);
    CHECK_EQ(calls, throw_at);
    CHECK_EQ(c.size(), count - erased_count);
    for (int key = 0; key < count; ++key) {
      CHECK_EQ(holds(c, key), !erased[key]);
    }
    // Still usable: the same call without the throw finishes the job.
    CHECK_EQ(metl::erase_if(c, [&](const auto& element) { return key_of(element) % 3 != 2; }),
             4 - erased_count);
    CHECK_EQ(c.size(), 2u);
    CHECK(holds(c, 2) && holds(c, 5));
  }
  CHECK_EQ(g_live, 0);
  CHECK_EQ(g_double_destroys, 0);
}

template <typename Map>
void check_map_erase_if_predicate_throw() {
  check_erase_if_predicate_throw<Map>([](Map& m, int key) { CHECK(m.try_emplace(key, armed(key)).second); },
                                      [](const auto& entry) { return entry.key; },
                                      [](const Map& m, int key) {
                                        const armed* const found = m.find_value(key);
                                        return found != nullptr && found->value == key;
                                      });
}

template <typename Set>
void check_set_erase_if_predicate_throw() {
  check_erase_if_predicate_throw<Set>([](Set& c, int key) { CHECK(c.try_emplace(armed(key)).second); },
                                      [](const armed& element) { return element.value; },
                                      [](const Set& c, int key) { return c.contains(armed(key)); });
}

}  // namespace

int main() {
  // ---- constructors --------------------------------------------------------
  check_constructor_throw<metl::fixed_vector<armed, 8>>([](auto& c) {
    for (int i = 0; i < 5; ++i)
      c.emplace_back(i);
  });
  check_constructor_throw<metl::ring_buffer<armed, 8>>([](auto& c) {
    for (int i = 0; i < 5; ++i)
      c.emplace_back(i);
  });
  check_constructor_throw<metl::fixed_deque<armed, 8>>([](auto& c) {
    for (int i = 0; i < 5; ++i)
      c.emplace_back(i);
  });
  check_constructor_throw<metl::flat_map<int, armed, 8>>([](auto& c) {
    for (int i = 0; i < 5; ++i)
      c.emplace(i, armed(i));
  });
  check_constructor_throw<metl::flat_set<armed, 8>>([](auto& c) {
    for (int i = 0; i < 5; ++i)
      c.emplace(armed(i));
  });
  check_constructor_throw<metl::static_unordered_map<int, armed, 8>>([](auto& c) {
    for (int i = 0; i < 5; ++i)
      c.emplace(i, armed(i));
  });
  check_constructor_throw<metl::static_unordered_set<armed, 8, armed_hash>>([](auto& c) {
    for (int i = 0; i < 5; ++i)
      c.emplace(armed(i));
  });

  // ---- moves of the containers that order or hash their elements ------------
  const auto fill_set = [](auto& c) {
    for (int i = 1; i <= 5; ++i)
      c.emplace(armed(i));
  };
  check_move_throw<metl::flat_set<armed, 8>>(fill_set);
  check_move_throw<metl::static_unordered_set<armed, 8, armed_hash>>(fill_set);
  check_move_throw<metl::static_unordered_set<armed, 8, throwing_armed_hash>>(fill_set);
  check_move_throw<metl::fixed_priority_queue<armed, 8>>(fill_set);

  // ---- flat_map / flat_set insert with a move throwing mid-shift -----------
  // Insert at the front of five elements, failing on the third relocation.
  for (int which = 0; which < 2; ++which) {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::flat_map<int, armed, 8> map;
      metl::flat_set<armed, 8> set;
      for (int i = 1; i <= 5; ++i) {
        map.emplace(i * 10, armed(i));
        set.emplace(armed(i * 10));
      }
      g_countdown = 3;
      bool threw = false;
      try {
        if (which == 0) {
          map.emplace(0, armed(0));
        } else {
          set.emplace(armed(0));
        }
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
      // The invariant is restored by clearing, as std::flat_map does.
      if (which == 0) {
        CHECK(map.empty());
      } else {
        CHECK(set.empty());
      }
    }
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }

  // ---- fixed_vector::swap with unequal sizes, tail move throwing -------
  for (int direction = 0; direction < 2; ++direction) {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::fixed_vector<armed, 8> shorter;
      metl::fixed_vector<armed, 8> longer;
      shorter.emplace_back(1);
      for (int i = 0; i < 5; ++i) {
        longer.emplace_back(10 + i);
      }
      // Swapping the one common element costs three operations (a move and two
      // move-assignments); the next two tail moves succeed and the third throws.
      g_countdown = 5;
      bool threw = false;
      try {
        if (direction == 0) {
          shorter.swap(longer);
        } else {
          longer.swap(shorter);
        }
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
    }
    CHECK_EQ(g_live, 0);  // the two elements moved before the throw too
    CHECK_EQ(g_double_destroys, 0);
  }

  // ---- flat_map / flat_set: clear() and destruction relocate nothing --------
  // clear() is noexcept and removes from the back, so no element needs to move.
  // Moving one would end in std::terminate if that move threw (#273).
  {
    const auto check_clear = [](auto& container, auto fill) {
      g_live = 0;
      g_double_destroys = 0;
      fill(container);
      const int before = g_moves;
      g_countdown = 0;  // the next copy, move or assignment of `armed` throws
      container.clear();
      g_countdown = -1;
      CHECK(container.empty());
      CHECK_EQ(g_moves - before, 0);
      CHECK_EQ(g_live, 0);
      CHECK_EQ(g_double_destroys, 0);
      fill(container);
      g_countdown = 0;  // and again through the destructor, at scope exit
    };
    {
      metl::flat_map<int, armed, 8> map;
      check_clear(map, [](auto& c) {
        for (int i = 1; i <= 5; ++i) {
          c.emplace(i, armed(i));
        }
      });
    }
    g_countdown = -1;
    CHECK_EQ(g_live, 0);
    {
      metl::flat_set<armed, 8> set;
      check_clear(set, [](auto& c) {
        for (int i = 1; i <= 5; ++i) {
          c.emplace(armed(i));
        }
      });
    }
    g_countdown = -1;
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }

  // ---- flat_map / flat_set with a non-move-assignable element ---------
  // Every element move of the insert in turn: building the entry, each step of
  // the shift, and the final move of the entry into the gap. Only throwing at
  // one of them left the last one, whose failure destroyed a dead slot and
  // leaked a live one, untested (#258). Inserted at the front and in the
  // middle: only the middle leaves live elements before the gap for the
  // handler to destroy (#442).
  for (int which = 0; which < 4; ++which) {
    const int key = which < 2 ? 0 : 25;
    for (int countdown = 0;; ++countdown) {
      g_live = 0;
      g_double_destroys = 0;
      bool threw = false;
      {
        metl::flat_map<int, pinned_armed, 8> map;
        metl::flat_set<pinned_armed, 8> set;
        for (int i = 1; i <= 5; ++i) {
          map.emplace(i * 10, pinned_armed(i));
          set.emplace(pinned_armed(i * 10));
        }
        g_countdown = countdown;
        try {
          if (which % 2 == 0) {
            map.emplace(key, pinned_armed(key));
          } else {
            set.emplace(pinned_armed(key));
          }
        } catch (int) {
          threw = true;
        }
        g_countdown = -1;
        if (threw) {
          // Cleared, or untouched when the throw came before anything moved.
          const std::size_t size = which % 2 == 0 ? map.size() : set.size();
          CHECK(size == 0 || size == 5);
        }
      }
      CHECK_EQ(g_live, 0);
      CHECK_EQ(g_double_destroys, 0);
      if (!threw) {
        CHECK(countdown > 3);  // the insert performs at least the moves above
        break;
      }
    }
  }

  // ---- erase_if's predicate ----------------------------------------------
  check_map_erase_if_predicate_throw<metl::flat_map<int, armed, 8>>();
  check_map_erase_if_predicate_throw<metl::static_unordered_map<int, armed, 8>>();
  check_set_erase_if_predicate_throw<metl::flat_set<armed, 8>>();
  check_set_erase_if_predicate_throw<metl::static_unordered_set<armed, 8, armed_hash>>();

  // ---- fixed_priority_queue keeps its heap order or empties ----------
  {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::fixed_priority_queue<armed, 16> queue;
      for (int i = 1; i <= 7; ++i) {
        queue.push(armed(i));
      }
      g_countdown = 3;  // throws inside the sift
      bool threw = false;
      try {
        queue.push(armed(100));
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
      // Either empty, or every pop comes out in non-increasing order.
      int previous = 1 << 30;
      bool ordered = true;
      while (!queue.empty()) {
        const int top = queue.top().value;
        ordered = ordered && top <= previous;
        previous = top;
        queue.pop();
      }
      CHECK(ordered);
    }
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }

  // ---- fixed_priority_queue::pop with a throwing comparator --------------
  // pop() also calls the comparator and T's move constructor.
  static_assert(!noexcept(std::declval<metl::fixed_priority_queue<int, 8, throwing_int_less>&>().pop()),
                "pop must not promise noexcept when the comparator can throw");
  static_assert(noexcept(std::declval<metl::fixed_priority_queue<int, 8>&>().pop()),
                "pop keeps noexcept for int with the default comparator");
  {
    metl::fixed_priority_queue<int, 8, throwing_int_less> queue;
    for (int i = 1; i <= 6; ++i) {
      queue.push(i);
    }
    g_countdown = 1;  // the second comparison inside pop throws
    bool threw = false;
    try {
      queue.pop();
    } catch (int) {
      threw = true;
    }
    g_countdown = -1;
    CHECK(threw);
    CHECK(queue.empty());  // cleared, not left with a broken heap
  }

  // ---- noexcept paths that run user code now propagate -------------
  static_assert(!noexcept(std::declval<metl::spsc_queue<copy_throws, 4>&>().try_push(
                    std::declval<const copy_throws&>())),
                "a throwing copy must not be hidden behind noexcept");
  static_assert(noexcept(std::declval<metl::spsc_queue<int, 4>&>().try_push(1)),
                "a nothrow T keeps the noexcept guarantee");
  static_assert(noexcept(std::declval<metl::mpmc_queue<int, 4>&>().try_push(1)),
                "a nothrow T keeps the noexcept guarantee");
  {
    metl::spsc_queue<copy_throws, 4> queue;
    const copy_throws item(5);
    g_countdown = 0;
    bool threw = false;
    try {
      (void)queue.try_push(item);
    } catch (int) {
      threw = true;
    }
    g_countdown = -1;
    CHECK(threw);
    CHECK(queue.empty());  // nothing was published
    CHECK(queue.try_push(copy_throws(7)));
  }
  {
    metl::mpmc_queue<copy_throws, 4> queue;
    const copy_throws item(5);
    g_countdown = 0;
    bool threw = false;
    try {
      (void)queue.try_push(item);
    } catch (int) {
      threw = true;
    }
    g_countdown = -1;
    CHECK(threw);
    // No ticket was claimed: the queue is still usable end to end. (A claimed,
    // never-published slot would make this pop spin as "not ready".)
    CHECK(queue.try_push(copy_throws(7)));
    copy_throws out;
    CHECK(queue.try_pop(out));
    CHECK_EQ(out.value, 7);
  }
  {
    const auto table = metl::make_lookup_table<int, copy_throws, 2>(
        std::array<metl::lookup_entry<int, copy_throws>, 2>{{{1, copy_throws(10)}, {2, copy_throws(20)}}});
    g_countdown = 0;
    bool threw = false;
    try {
      (void)table.value_or(1, copy_throws(0));
    } catch (int) {
      threw = true;
    }
    g_countdown = -1;
    CHECK(threw);
  }
  {
    const std::array<metl::fsm_transition<fsm_state, fsm_event>, 1> table{
        {{fsm_state::idle,
          fsm_event::go,
          fsm_state::busy,
          metl::delegate<void(fsm_state, fsm_event, fsm_state)>::from_function<&throwing_action>()}}};
    metl::fsm<fsm_state, fsm_event, 1> machine(fsm_state::idle, table);
    bool threw = false;
    try {
      (void)machine.dispatch(fsm_event::go);
    } catch (int) {
      threw = true;
    }
    CHECK(threw);
    CHECK(machine.current_state() == fsm_state::busy);
  }
  // An insert moves one element, the new one into its slot, however much was
  // erased before. Moving others would need a handler where a move can throw.
  {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::static_unordered_map<int, armed, 16> map;
      int most_moves_in_one_insert = 0;
      for (int round = 0; round < 20; ++round) {
        for (int k = 0; k < 10; ++k) {
          armed value(k);
          const int before = g_moves;
          CHECK(map.try_emplace(round * 100 + k, static_cast<armed&&>(value)).second);
          const int moved = g_moves - before;
          most_moves_in_one_insert = moved > most_moves_in_one_insert ? moved : most_moves_in_one_insert;
        }
        for (int k = 0; k < 10; ++k) {
          CHECK(map.erase(round * 100 + k));
        }
      }
      CHECK_EQ(most_moves_in_one_insert, 1);
      CHECK(map.empty());
      CHECK(map.try_emplace(5, armed(5)).second);
      CHECK(map.contains(5));
    }
    CHECK_EQ(g_live, 0);
  }

  // ---- lookups and erase are noexcept only when user code cannot throw --
  using int_map = metl::flat_map<int, int, 8>;
  using ranked_set = metl::flat_set<ranked, 8>;
  using throwing_map = metl::flat_map<int, int, 8, throwing_int_less>;
  using int_table = metl::static_unordered_map<int, int, 8>;
  using throwing_table = metl::static_unordered_map<int, int, 8, throwing_int_hash>;
  static_assert(noexcept(std::declval<const int_map&>().find(1)), "default comparator keeps noexcept");
  static_assert(noexcept(std::declval<int_map&>().erase(1)), "nothrow-movable entries keep erase noexcept");
  static_assert(noexcept(std::declval<const ranked_set&>().contains(ranked{1})),
                "std::less over a noexcept operator< keeps noexcept");
  static_assert(noexcept(std::declval<const int_table&>().find(1)),
                "std::hash / std::equal_to keep noexcept");
  static_assert(!noexcept(std::declval<const throwing_map&>().find(1)), "a throwing comparator propagates");
  static_assert(!noexcept(std::declval<const throwing_table&>().find(1)), "a throwing hasher propagates");
  static_assert(!noexcept(std::declval<metl::flat_map<int, armed, 8>&>().erase(1)),
                "erase relocating a throwing-move element propagates");
  static_assert(noexcept(std::declval<metl::fixed_priority_queue<ranked, 8>&>().pop()),
                "pop keeps noexcept for std::less over a noexcept operator<");

  // A throwing comparator in a lookup propagates.
  {
    throwing_map map;
    (void)map.try_emplace(1, 10);
    (void)map.try_emplace(2, 20);
    g_countdown = 0;
    bool threw = false;
    try {
      (void)map.find(2);
    } catch (int) {
      threw = true;
    }
    g_countdown = -1;
    CHECK(threw);
    CHECK_EQ(map.size(), 2u);  // a lookup changes nothing
  }

  // flat_map::erase whose relocation throws: cleared, nothing leaked or
  // destroyed twice.
  {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::flat_map<int, armed, 8> map;
      for (int i = 0; i < 5; ++i) {
        map.emplace(i, armed(i));
      }
      g_countdown = 1;  // moving the erased element out, then the first relocation throws
      bool threw = false;
      try {
        (void)map.erase(0);
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
      CHECK(map.empty());
    }
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }

  // The same, erasing from the middle with a later relocation throwing, so the
  // handler has live elements before the failed slot to destroy (#442).
  {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::flat_map<int, armed, 8> map;
      for (int i = 0; i < 5; ++i) {
        map.emplace(i, armed(i));
      }
      g_countdown = 2;  // moving the erased element out, relocating 2 -> 1, then 3 -> 2 throws
      bool threw = false;
      try {
        (void)map.erase(1);
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
      CHECK(map.empty());
    }
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }

  // flat_set::erase from the middle with a later relocation throwing: the same
  // handler as flat_map's, emptied with nothing leaked or destroyed twice (#776).
  {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::flat_set<armed, 8> set;
      for (int i = 0; i < 5; ++i) {
        CHECK(set.try_emplace(armed(i)).second);
      }
      const armed key(1);
      g_countdown = 2;  // moving the erased element out, relocating 2 -> 1, then 3 -> 2 throws
      bool threw = false;
      try {
        (void)set.erase(key);
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
      CHECK(set.empty());
    }
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }

  // A hasher that throws in an insert changes nothing: it is asked before
  // anything else happens, and only once.
  {
    throwing_table table;
    for (int k = 0; k < 6; ++k) {
      CHECK(table.try_emplace(k, k).second);
    }
    for (int k = 0; k < 3; ++k) {
      CHECK(table.erase(k));
    }
    g_countdown = 0;
    bool threw = false;
    try {
      (void)table.try_emplace(100, 100);
    } catch (int) {
      threw = true;
    }
    CHECK(threw);
    CHECK_EQ(table.size(), std::size_t{3});
    g_countdown = 1;  // a second call would throw
    CHECK(table.try_emplace(7, 70).second);
    g_countdown = -1;
    for (const int k : {3, 4, 5, 7}) {
      CHECK(table.contains(k));
    }

    // erase(iterator) is noexcept and hashes the key to find its chain. If that
    // throws, it finds the element another way.
    for (const int k : {4, 7, 3, 5}) {
      const auto pos = table.find(k);
      g_countdown = 0;
      (void)table.erase(pos);
      g_countdown = -1;
      CHECK(!table.contains(k));
    }
    CHECK(table.empty());
  }
  {
    metl::static_unordered_set<int, 8, throwing_int_hash> set;
    for (int k = 0; k < 6; ++k) {
      CHECK(set.try_emplace(k).second);
    }
    for (const int k : {2, 5, 0, 1, 4, 3}) {
      const auto pos = set.find(k);
      g_countdown = 0;
      (void)set.erase(pos);
      CHECK_EQ(g_countdown, -1);  // it did throw
      g_countdown = -1;
      CHECK(!set.contains(k));
    }
    CHECK(set.empty());
  }

  // ---- fixed_deque::try_emplace_front: a throwing constructor gives the slot back
  {
    g_live = 0;
    g_double_destroys = 0;
    {
      metl::fixed_deque<armed, 4> deque;
      deque.emplace_back(1);
      deque.emplace_back(2);
      const armed source(9);
      g_countdown = 0;
      bool threw = false;
      try {
        (void)deque.try_emplace_front(source);
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      CHECK(threw);
      CHECK_EQ(deque.size(), 2u);
      CHECK_EQ(deque.front().value, 1);  // head is back on a live element
      CHECK(deque.try_emplace_front(source));
      CHECK_EQ(deque.front().value, 9);
      CHECK_EQ(deque.size(), 3u);
    }
    CHECK_EQ(g_live, 0);
    CHECK_EQ(g_double_destroys, 0);
  }

  // ---- swap: a throw at any step leaks nothing (#348) ------------------------
  {
    const auto back = [](auto& c, int first, int count) {
      for (int i = 0; i < count; ++i) {
        c.emplace_back(first + i);
      }
    };
    const auto push = [](auto& c, int first, int count) {
      for (int i = 0; i < count; ++i) {
        c.emplace(first + i);
      }
    };
    check_swap_throw<metl::ring_buffer<armed, 8>>(back, false);
    check_swap_throw<metl::fixed_deque<armed, 8>>(back, false);
    check_swap_throw<metl::fixed_priority_queue<armed, 8>>(push, true);
    check_swap_throw<metl::flat_set<armed, 8>>(
        [](auto& c, int first, int count) {
          for (int i = 0; i < count; ++i) {
            c.emplace(armed(first + i));
          }
        },
        true);
    check_swap_throw<metl::static_unordered_set<armed, 8, armed_hash>>(
        [](auto& c, int first, int count) {
          for (int i = 0; i < count; ++i) {
            c.emplace(armed(first + i));
          }
        },
        true);
    const auto keyed = [](auto& c, int first, int count) {
      for (int i = 0; i < count; ++i) {
        c.emplace(first + i, armed(first + i));
      }
    };
    check_swap_throw<metl::flat_map<int, armed, 8>>(keyed, true);
    check_swap_throw<metl::static_unordered_map<int, armed, 8>>(keyed, true);
    // The same keys in both, so swap relocates each pair through a temporary.
    // A throw there must not leave a destroyed slot marked occupied.
    const auto same_keys = [](auto& c, int first, int count) {
      for (int i = 0; i < count; ++i) {
        c.emplace(i, armed(first + i));
      }
    };
    check_swap_throw<metl::static_unordered_map<int, armed, 8>>(same_keys, true);
  }

  functor_overloads();

  return metl_test::exit_code();
}

#else

int main() {
  return metl_test::skip("throwing_element_test", "built without exceptions");
}

#endif  // !METL_NO_EXCEPTIONS
