// Containers that order or hash their elements keep that rule whenever user
// code can look (#801, #802, #803).
//
// Two moments let user code see a container part-way through an operation:
//
//   - an exception thrown by an element's copy, move or assignment, or by the
//     comparator or hasher, leaves the operation unfinished;
//   - an element's destructor runs while the operation is still going on.
//
// Each was tested case by case, per container and per operation, and the cases
// nobody listed were the broken ones. This runs every operation of every such
// container with a throw at every step, and looks from every destructor.
//
// From a destructor two things are checked, each in its own pass:
//
//   - looking: while a container removes elements, or empties itself after a
//     throw, it keeps its rule. Not promised while it only relocates elements,
//     as swap and a heap's sift do: a temporary may end half-way there.
//   - unregistering: the element erases itself from both containers, in any
//     operation, and nothing is destroyed twice or leaked.
//
// The rule: size() counts what iteration shows, and a lookup of each element
// shown finds that very element. For the heap: no child outranks its parent.

#include "metl_check.hpp"

#include <cstddef>
#include <cstdio>
#include <type_traits>
#include <utility>

#include <metl/fixed_priority_queue.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

#if METL_NO_EXCEPTIONS
int main() {
  return metl_test::skip("invariant_sweep_test", "needs exceptions");
}
#else

namespace {

constexpr int kMovedFrom = -1;
int g_countdown = -1;  // throws when it reaches 0; negative = never
void (*g_on_end)(int id) = nullptr;

// Every live element holds a ticket. A plain count would hide a leak and a
// double destroy that cancel out. Tickets rather than addresses, which CodeQL
// reports as escaping (cpp/stack-address-escape).
constexpr std::size_t kTickets = 128;
bool g_taken[kTickets] = {};
int g_mistakes = 0;
std::size_t take_ticket() {
  for (std::size_t ticket = 0; ticket < kTickets; ++ticket) {
    if (!g_taken[ticket]) {
      g_taken[ticket] = true;
      return ticket;
    }
  }
  ++g_mistakes;
  return 0;
}
void give_back(std::size_t ticket) {
  g_mistakes += g_taken[ticket] ? 0 : 1;  // destroyed twice
  g_taken[ticket] = false;
}
void retire_the_rest() {
  for (bool& taken : g_taken) {
    g_mistakes += taken ? 1 : 0;  // leaked
    taken = false;
  }
}

void tick() {
  if (g_countdown > 0) {
    --g_countdown;
  } else if (g_countdown == 0) {
    g_countdown = -1;
    throw 42;
  }
}

// `MoveThrows` false lets the unordered tables rebuild in place, and flat_map
// and flat_set relocate without a handler: other code than the true form runs.
template <bool MoveThrows>
struct element {
  int id;
  std::size_t ticket = 0;

  explicit element(int i) noexcept : id(i), ticket(take_ticket()) {}
  element(const element& other) : id(other.id) {
    tick();
    ticket = take_ticket();
  }
  element(element&& other) noexcept(!MoveThrows) : id(other.id) {
    if constexpr (MoveThrows) {
      tick();
    }
    other.id = kMovedFrom;
    ticket = take_ticket();
  }
  element& operator=(const element& other) {
    tick();
    id = other.id;
    return *this;
  }
  element& operator=(element&& other) noexcept(!MoveThrows) {
    if constexpr (MoveThrows) {
      tick();
    }
    const int taken = other.id;
    other.id = kMovedFrom;
    id = taken;
    return *this;
  }
  // The shell a relocation leaves behind is not an element any more, so only
  // the end of a real one calls back.
  ~element() {
    give_back(ticket);
    if (id != kMovedFrom && g_on_end != nullptr) {
      g_on_end(id);
    }
  }
};

template <bool M>
int id_of(const element<M>& e) {
  return e.id;
}
int id_of(int id) {
  return id;
}
struct less {
  template <typename T>
  bool operator()(const T& a, const T& b) const {
    tick();
    return id_of(a) < id_of(b);
  }
};
struct equal {
  template <typename T>
  bool operator()(const T& a, const T& b) const {
    tick();
    return id_of(a) == id_of(b);
  }
};
// Two buckets for every key, so most elements are reachable only by probing.
struct hash {
  template <typename T>
  std::size_t operator()(const T& key) const {
    tick();
    return static_cast<std::size_t>(id_of(key)) % 2;
  }
};

template <typename Entry>
auto key_of(const Entry& entry, int) -> decltype((entry.key)) {
  return entry.key;
}
template <typename Entry>
const Entry& key_of(const Entry& entry, long) {
  return entry;
}

template <typename C>
bool keeps_its_rule(const C& c) {
  std::size_t walked = 0;
  for (const auto& entry : c) {
    ++walked;
    const auto found = c.find(key_of(entry, 0));
    if (found == c.end() || &*found != &entry) {
      return false;
    }
  }
  return walked == c.size();
}
template <typename T, std::size_t N, typename L>
bool keeps_its_rule(const metl::fixed_priority_queue<T, N, L>& queue) {
  const auto heap = queue.as_span();
  for (std::size_t i = 1; i < heap.size(); ++i) {
    if (id_of(heap[(i - 1) / 2]) < id_of(heap[i])) {
      return false;
    }
  }
  return true;
}

// The two containers an operation works on, where the destructors find them.
template <typename C>
C& watched(int which) {
  static C containers[2];
  return containers[which];
}
int g_broken_looks = 0;

template <typename C>
void unregister_from(C& c, int id) {
  (void)c.erase(typename C::key_type(id));
}
template <typename T, std::size_t N, typename L>
void unregister_from(metl::fixed_priority_queue<T, N, L>& queue, int id) {
  (void)queue.erase_if([id](const T& e) { return e.id == id; });
}

// The callbacks. Neither throws nor calls itself again.
template <typename C, bool Unregister>
void on_end(int id) {
  const int countdown = std::exchange(g_countdown, -1);
  void (*const hook)(int) = std::exchange(g_on_end, nullptr);
  for (int which = 0; which < 2; ++which) {
    C& c = watched<C>(which);
    if constexpr (Unregister) {
      unregister_from(c, id);
    } else if (!keeps_its_rule(c)) {
      ++g_broken_looks;
    }
  }
  g_on_end = hook;
  g_countdown = countdown;
}

template <typename K, typename V, std::size_t N, typename L>
void add(metl::flat_map<K, V, N, L>& c, int id) {
  (void)c.emplace(K(id), V(id));
}
template <typename K, typename V, std::size_t N, typename H, typename E>
void add(metl::static_unordered_map<K, V, N, H, E>& c, int id) {
  (void)c.emplace(K(id), V(id));
}
template <typename C>
void add(C& c, int id) {
  (void)c.emplace(typename C::value_type(id));
}

template <typename C>
struct is_heap : std::false_type {};
template <typename T, std::size_t N, typename L>
struct is_heap<metl::fixed_priority_queue<T, N, L>> : std::true_type {};

// A map whose key is an element copies it when it relocates, the key being
// const, so real elements end where nothing is removed. No callback there.
template <typename C>
struct relocates_by_copy : std::false_type {};
template <bool M, typename V, std::size_t N, typename L>
struct relocates_by_copy<metl::flat_map<element<M>, V, N, L>> : std::true_type {};
template <bool M, typename V, std::size_t N, typename H, typename E>
struct relocates_by_copy<metl::static_unordered_map<element<M>, V, N, H, E>> : std::true_type {};

enum class kind { removes, relocates };

// Runs `operation(a, b)` on containers of five and three elements with the
// n-th step throwing, for every n until it gets through.
template <typename C, typename Operation>
void sweep_with(const char* container, const char* name, void (*callback)(int), Operation operation) {
  bool threw = true;
  int step = 0;
  int broken_after = 0;
  g_broken_looks = 0;
  g_mistakes = 0;
  for (; threw && step < 400; ++step) {
    threw = false;
    {
      C& a = watched<C>(0);
      C& b = watched<C>(1);
      for (const int id : {5, 1, 4, 2, 3}) {
        add(a, id * 10);
      }
      for (const int id : {6, 3, 7}) {
        add(b, id * 10);
      }
      g_on_end = callback;
      g_countdown = step;
      try {
        operation(a, b);
      } catch (int) {
        threw = true;
      }
      g_countdown = -1;
      g_on_end = nullptr;
      broken_after += keeps_its_rule(a) && keeps_its_rule(b) ? 0 : 1;
      // Still usable.
      a.clear();
      add(a, 1);
      broken_after += keeps_its_rule(a) && a.size() == 1 ? 0 : 1;
      a.clear();
      g_on_end = callback;
      b.clear();
      g_on_end = nullptr;
    }
    retire_the_rest();
  }
  if (threw || broken_after != 0 || g_broken_looks != 0 || g_mistakes != 0) {
    std::fprintf(stderr,
                 "  %s, %s: %d steps; broken after %d; %d broken looks; %d destroyed twice or leaked%s\n",
                 container,
                 name,
                 step,
                 broken_after,
                 g_broken_looks,
                 g_mistakes,
                 threw ? "; never got through" : "");
    CHECK(false);
  }
}

template <typename C, typename Operation>
void sweep(const char* container, const char* name, kind what, Operation operation) {
  if constexpr (relocates_by_copy<C>::value) {
    sweep_with<C>(container, name, nullptr, operation);
  } else {
    sweep_with<C>(container, name, &on_end<C, true>, operation);
    sweep_with<C>(container, name, what == kind::removes ? &on_end<C, false> : nullptr, operation);
  }
}

template <typename C>
void sweep_all(const char* name) {
  sweep<C>(name, "move construct", kind::removes, [](C& a, C&) { const C taken(std::move(a)); });
  sweep<C>(name, "move assign", kind::removes, [](C& a, C& b) { b = std::move(a); });
  sweep<C>(name, "copy construct", kind::removes, [](C& a, C&) { const C copy(a); });
  sweep<C>(name, "copy assign", kind::removes, [](C& a, C& b) { b = a; });
  sweep<C>(name, "swap", kind::relocates, [](C& a, C& b) { a.swap(b); });
  sweep<C>(name, "std-style swap", kind::relocates, [](C& a, C& b) {
    using std::swap;
    swap(b, a);
  });
  sweep<C>(name, "clear", kind::removes, [](C& a, C&) { a.clear(); });
  sweep<C>(
      name, "insert first", is_heap<C>::value ? kind::relocates : kind::removes, [](C& a, C&) { add(a, 5); });
  sweep<C>(name, "insert middle", is_heap<C>::value ? kind::relocates : kind::removes, [](C& a, C&) {
    add(a, 25);
  });
  sweep<C>(
      name, "insert last", is_heap<C>::value ? kind::relocates : kind::removes, [](C& a, C&) { add(a, 99); });
  if constexpr (is_heap<C>::value) {
    sweep<C>(name, "pop", kind::relocates, [](C& a, C&) { a.pop(); });
    sweep<C>(name, "erase_if", kind::removes, [](C& a, C&) {
      (void)a.erase_if([](const auto& e) {
        tick();
        return id_of(e) % 20 == 0;
      });
    });
  } else {
    sweep<C>(name, "insert present", is_heap<C>::value ? kind::relocates : kind::removes, [](C& a, C&) {
      add(a, 30);
    });
    sweep<C>(name, "erase first", kind::removes, [](C& a, C&) { (void)a.erase(a.begin()); });
    sweep<C>(name, "erase key", kind::removes, [](C& a, C&) { (void)a.erase(typename C::key_type(30)); });
    sweep<C>(name, "churn", kind::removes, [](C& a, C&) {
      for (int id = 0; id < 12; ++id) {
        add(a, 200 + id);
        (void)a.erase(typename C::key_type(200 + id));
      }
    });
    sweep<C>(name, "erase_if", kind::removes, [](C& a, C&) {
      (void)metl::erase_if(a, [](const auto& e) {
        tick();
        return id_of(key_of(e, 0)) % 20 == 0;
      });
    });
  }
}

template <bool MoveThrows>
void sweep_containers(const char* moves) {
  using e = element<MoveThrows>;
  std::printf("elements whose move %s\n", moves);
  sweep_all<metl::flat_set<e, 8, less>>("flat_set");
  sweep_all<metl::flat_map<int, e, 8, less>>("flat_map<int, element>");
  sweep_all<metl::flat_map<e, e, 8, less>>("flat_map<element, element>");
  sweep_all<metl::static_unordered_set<e, 8, hash, equal>>("static_unordered_set");
  sweep_all<metl::static_unordered_map<int, e, 8, hash, equal>>("static_unordered_map<int, element>");
  // GCC 9 leaks the key when building the value beside it throws (#805).
#if !defined(__GNUC__) || defined(__clang__) || __GNUC__ >= 10
  sweep_all<metl::static_unordered_map<e, e, 8, hash, equal>>("static_unordered_map<element, element>");
#endif
  sweep_all<metl::fixed_priority_queue<e, 8, less>>("fixed_priority_queue");
}

}  // namespace

int main() {
  sweep_containers<true>("may throw");
  sweep_containers<false>("cannot throw");
  return metl_test::exit_code();
}

#endif  // METL_NO_EXCEPTIONS
