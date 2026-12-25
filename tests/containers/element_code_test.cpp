// Code of an element that changes the container running it (#843).
//
// The rule: while code of an element runs -- a constructor, copy, move,
// assignment, destructor, comparator or hasher -- the container that runs it is
// not used. One exception: the destructor of an element removed by a pop, erase
// or clear may remove others.
//
// This runs every operation of every container, and from every step at which
// element code runs, an insert, an erase or a clear of that container. At
// METL_HARDENING_DEBUG each must either be harmless or stop at an assertion:
// no element built over a live one, destroyed twice, leaked or used when dead,
// and no order broken.
#undef METL_HARDENING
#undef METL_PROJECT_HARDENING
#define METL_HARDENING 2

#include "assert_trip.hpp"
#include "metl_check.hpp"

#include <cstddef>
#include <cstdio>
#include <new>
#include <type_traits>
#include <utility>

#include <metl/fixed_deque.hpp>
#include <metl/fixed_priority_queue.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/ring_buffer.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

enum class step : unsigned char { construct, copy, move, assign, destroy, compare, hash };

// ---- What a case does, and when ------------------------------------------------

int g_countdown = -1;        // the hook runs when it reaches 0; negative = never
void (*g_hook)() = nullptr;  // the action from inside element code
bool g_fired = false;
step g_fired_at = step::construct;
int g_mistakes = 0;

void run(step at) {
  if (g_countdown < 0) {
    return;
  }
  if (g_countdown-- == 0) {
    g_fired = true;
    g_fired_at = at;
    g_hook();
  }
}

// ---- The element ------------------------------------------------------------------

constexpr std::size_t kTickets = 64;
bool g_taken[kTickets] = {};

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
std::size_t alive() {
  std::size_t count = 0;
  for (const bool taken : g_taken) {
    count += taken ? 1U : 0U;
  }
  return count;
}

struct element {
  int value;
  std::size_t ticket = 0;

  // NOLINTNEXTLINE(google-explicit-constructor,hicpp-explicit-conversions): the maps build it from an int
  element(int v) : value(v) {
    run(step::construct);
    ticket = take_ticket();
  }
  element(const element& other) : value(other.value) {
    other.must_live();
    run(step::copy);
    ticket = take_ticket();
  }
  element(element&& other) noexcept : value(other.value) {
    other.must_live();
    run(step::move);
    ticket = take_ticket();
  }
  element& operator=(const element& other) {
    assign(other);
    return *this;
  }
  element& operator=(element&& other) noexcept {
    assign(other);
    return *this;
  }
  ~element() {
    must_live();
    run(step::destroy);
    must_live();
    g_taken[ticket] = false;
  }

  void must_live() const { g_mistakes += g_taken[ticket] ? 0 : 1; }
  void assign(const element& other) {
    must_live();
    other.must_live();
    value = other.value;
    run(step::assign);
  }
  friend bool operator<(const element& a, const element& b) {
    a.must_live();
    b.must_live();
    run(step::compare);
    return a.value < b.value;
  }
  friend bool operator==(const element& a, const element& b) {
    a.must_live();
    b.must_live();
    run(step::compare);
    return a.value == b.value;
  }
};
struct hash_element {
  std::size_t operator()(const element& e) const {
    e.must_live();
    run(step::hash);
    return static_cast<std::size_t>(e.value);
  }
};

// ---- What differs between the containers --------------------------------------------

struct every_other {
  int calls = 0;
  template <typename Item>
  bool operator()(const Item&) {
    return calls++ % 2 == 0;
  }
};

template <typename C>
void check_live(const C& c) {
  std::size_t shown = 0;
  for (const element& e : c) {
    e.must_live();
    ++shown;
  }
  g_mistakes += shown == c.size() ? 0 : 1;
}

struct vector_ops {
  using type = metl::fixed_vector<element, 5>;
  static void insert(type& c, int v) {
    if (v < 3) {
      c.emplace(c.begin(), v);
    } else {
      c.emplace_back(v);
    }
  }
  static void remove(type& c) { c.erase(c.begin()); }
  static void check(const type& c) { check_live(c); }
  template <typename One>
  static void others(One one) {
    one("erase a range", [](type& c) { c.erase(c.begin(), c.begin() + 2); });
    one("pop_back", [](type& c) { c.pop_back(); });
    one("insert a copy", [](type& c) { c.insert(c.begin(), element(3)); });
    one("assign copies", [](type& c) { c.assign(4, element(7)); });
    one("resize up", [](type& c) { c.resize(5, element(7)); });
    one("resize down", [](type& c) { c.resize(1, element(7)); });
  }
};
struct deque_ops {
  using type = metl::fixed_deque<element, 5>;
  static void insert(type& c, int v) {
    if (v < 3) {
      c.emplace_front(v);
    } else {
      c.emplace_back(v);
    }
  }
  static void remove(type& c) { c.pop_front(); }
  static void check(const type& c) { check_live(c); }
  template <typename One>
  static void others(One one) {
    one("emplace_back", [](type& c) { c.emplace_back(3); });
    one("pop_back", [](type& c) { c.pop_back(); });
  }
};
struct ring_ops {
  using type = metl::ring_buffer<element, 5>;
  static void insert(type& c, int v) { c.emplace_back(v); }
  static void remove(type& c) { c.pop_front(); }
  static void check(const type& c) { check_live(c); }
  template <typename One>
  static void others(One one) {
    one("push_overwrite", [](type& c) { c.push_overwrite(element(3)); });
  }
};
template <typename Set, bool Sorted>
struct set_ops {
  using type = Set;
  static void insert(type& c, int v) { (void)c.try_emplace(element(v)); }
  static void remove(type& c) { c.erase(c.begin()); }
  static void check(const type& c) {
    check_live(c);
    int last = -1;
    for (const element& e : c) {
      g_mistakes += !Sorted || last < e.value ? 0 : 1;
      last = e.value;
    }
  }
  template <typename One>
  static void others(One one) {
    one("find", [](type& c) { (void)c.find(element(6)); });
  }
};
template <typename Map>
struct map_ops {
  using type = Map;
  static void insert(type& c, int v) { (void)c.try_emplace(element(v), v); }
  static void remove(type& c) { c.erase(c.begin()); }
  static void check(const type& c) {
    std::size_t shown = 0;
    for (const auto& item : c) {
      item.key.must_live();
      item.value.must_live();
      ++shown;
    }
    g_mistakes += shown == c.size() ? 0 : 1;
  }
  template <typename One>
  static void others(One one) {
    one("find_value", [](type& c) { (void)c.find_value(element(6)); });
    one("insert_or_assign, new", [](type& c) { (void)c.insert_or_assign(element(3), element(3)); });
    one("insert_or_assign, old", [](type& c) { (void)c.insert_or_assign(element(4), element(3)); });
  }
};
struct heap_ops {
  using type = metl::fixed_priority_queue<element, 5>;
  static void insert(type& c, int v) { (void)c.try_emplace(v); }
  static void remove(type& c) { c.pop(); }
  static void check(const type& c) {
    const auto heap = c.as_span();
    for (std::size_t i = 0; i < heap.size(); ++i) {
      heap[i].must_live();
      g_mistakes += i == 0 || heap[(i - 1) / 2].value >= heap[i].value ? 0 : 1;
    }
  }
  template <typename One>
  static void others(One one) {
    one("member erase_if", [](type& c) { (void)c.erase_if(every_other()); });
  }
};

// Not every container has these.
template <typename C, typename = void>
struct has_keys : std::false_type {};
template <typename C>
struct has_keys<C, std::void_t<typename C::key_type>> : std::true_type {};
template <typename C, typename = void>
struct has_equality : std::false_type {};
template <typename C>
struct has_equality<C, std::void_t<decltype(std::declval<const C&>() == std::declval<const C&>())>>
    : std::true_type {};
template <typename C, typename = void>
struct has_erase_if : std::false_type {};
template <typename C>
struct has_erase_if<C, std::void_t<decltype(erase_if(std::declval<C&>(), every_other()))>> : std::true_type {
};

// ---- The sweep ----------------------------------------------------------------------

struct counts {
  int harmless = 0;
  int stopped = 0;
  int broken = 0;
};

// Three containers in storage no destructor runs for: a stop longjmps out of a
// container at work, and nothing may touch it again.
template <typename Ops>
struct sweep {
  using type = typename Ops::type;
  using operation = void (*)();

  static type*& a() {
    static type* p = nullptr;
    return p;
  }
  static type*& b() {
    static type* p = nullptr;
    return p;
  }
  static type*& c() {
    static type* p = nullptr;
    return p;
  }

  static inline void (*g_op)(type&) = nullptr;

  static void insert_into_a() {
    if (!a()->full()) {
      Ops::insert(*a(), 9);
    }
  }
  static void remove_from_a() {
    if (!a()->empty()) {
      Ops::remove(*a());
    }
  }
  static void clear_a() { a()->clear(); }

  static void one(const char* container, const char* name, operation op, counts& total) {
    struct action {
      const char* name;
      void (*run)();
    };
    static constexpr action actions[] = {
        {"insert", &insert_into_a}, {"remove", &remove_from_a}, {"clear", &clear_a}};
    for (const action& act : actions) {
      for (int at = 0; at < 200; ++at) {
        alignas(type) static unsigned char raw[3][sizeof(type)];
        for (bool& taken : g_taken) {
          taken = false;
        }
        a() = ::new (static_cast<void*>(raw[0])) type();
        b() = ::new (static_cast<void*>(raw[1])) type();
        for (const int v : {2, 4, 6}) {
          Ops::insert(*a(), v);
        }
        for (const int v : {1, 4}) {
          Ops::insert(*b(), v);
        }
        c() = ::new (static_cast<void*>(raw[2])) type(*a());
        g_mistakes = 0;
        g_fired = false;
        g_hook = act.run;
        g_countdown = at;
        const bool stopped = metl_test::trips(op);
        g_countdown = -1;
        if (!g_fired) {
          CHECK(!stopped);  // the operation itself is legal
          break;
        }
        if (stopped) {
          ++total.stopped;
          // The exception: nothing a removed element's destructor removes stops.
          continue;
        }
        Ops::check(*a());
        Ops::check(*b());
        Ops::check(*c());
        if (g_mistakes == 0) {
          a()->~type();
          b()->~type();
          c()->~type();
          g_mistakes += alive() == 0 ? 0 : 1;
        }
        if (g_mistakes == 0) {
          ++total.harmless;
        } else {
          ++total.broken;
          std::fprintf(stderr,
                       "  %s: %s from element code (kind %d, step %d) during %s went unnoticed\n",
                       container,
                       act.name,
                       static_cast<int>(g_fired_at),
                       at,
                       name);
        }
      }
    }
  }

  static counts all(const char* container) {
    counts total;
    one(container, "insert", [] { Ops::insert(*a(), 3); }, total);
    one(container, "insert in front", [] { Ops::insert(*a(), 1); }, total);
    one(container, "remove", [] { Ops::remove(*a()); }, total);
    one(container, "clear", [] { a()->clear(); }, total);
    one(container, "swap", [] { a()->swap(*b()); }, total);
    one(container, "copy assign", [] { *a() = *b(); }, total);
    one(container, "copy assign from it", [] { *b() = *a(); }, total);
    one(container, "move assign", [] { *a() = std::move(*b()); }, total);
    one(container, "move assign from it", [] { *b() = std::move(*a()); }, total);
    one(container, "copy construct", [] { const type copy(*a()); }, total);
    one(container, "move construct", [] { const type taken(std::move(*a())); }, total);
    if constexpr (has_keys<type>::value) {
      one(container, "look up", [] { (void)std::as_const(*a()).contains(element(4)); }, total);
      one(container, "erase a key", [] { (void)a()->erase(element(4)); }, total);
    }
    if constexpr (has_equality<type>::value) {
      // Equal contents, so a comparison reads to the end. c() is a copy of *a().
      one(container, "== on the left", [] { (void)(std::as_const(*a()) == *c()); }, total);
      one(container, "== on the right", [] { (void)(std::as_const(*c()) == *a()); }, total);
      one(container, "< on the left", [] { (void)(std::as_const(*a()) < *c()); }, total);
      one(container, "< on the right", [] { (void)(std::as_const(*c()) < *a()); }, total);
    }
    if constexpr (has_erase_if<type>::value) {
      one(container, "erase_if", [] { (void)erase_if(*a(), every_other()); }, total);
    }
    Ops::others([&](const char* name, void (*op)(type&)) {
      g_op = op;
      one(container, name, [] { g_op(*a()); }, total);
    });
    CHECK_EQ(total.broken, 0);
    CHECK(total.stopped > 0);
    CHECK(total.harmless > 0);
    return total;
  }

  // The exception to the rule, by name: a removed element's destructor removes.
  static void removal_may_nest() {
    for (void (*const act)() : {&remove_from_a, &clear_a}) {
      static type target;  // not automatic: element code reaches it through a()
      a() = &target;
      for (const int v : {2, 4, 6}) {
        Ops::insert(target, v);
      }
      g_fired = false;
      g_hook = act;
      g_countdown = 0;  // clear() runs no other element code first
      const bool stopped = metl_test::trips([] { a()->clear(); });
      g_countdown = -1;
      CHECK(g_fired);
      CHECK(!stopped);
      CHECK(target.empty());
    }
  }
};

template <typename Ops>
void check(const char* container) {
  (void)sweep<Ops>::all(container);
  sweep<Ops>::removal_may_nest();
}

// The hook destroys the container itself. Its elements may have no destructor to
// notice that; the container's in-use mark does (#271).
struct plain {
  int value;
  explicit plain(int v) noexcept : value(v) {}
  plain(const plain& other) noexcept : value(other.value) { run(step::copy); }
  plain& operator=(const plain&) = default;
};
struct hooked_less {
  bool operator()(int a, int b) const noexcept {
    run(step::compare);
    return a < b;
  }
};
using plain_vector = metl::fixed_vector<plain, 4>;
using plain_map = metl::flat_map<int, int, 4, hooked_less>;

template <typename C>
C* g_dying = nullptr;

template <typename C, typename Op>
void check_destroyed_while_running(Op op) {
  alignas(C) static unsigned char room[sizeof(C)];
  C* const container = ::new (static_cast<void*>(room)) C;
  g_dying<C> = container;
  g_countdown = -1;
  op(*container);  // one element, so that the second call runs element code
  g_hook = [] { g_dying<C>->~C(); };
  g_countdown = 0;
  CHECK(metl_test::trips([&] { op(*container); }));
  g_countdown = -1;
}

}  // namespace

int main() {
  check_destroyed_while_running<plain_vector>([](plain_vector& c) {
    const plain element(1);
    (void)c.try_push_back(element);
  });
  check_destroyed_while_running<plain_map>([](plain_map& c) { (void)c.try_emplace(1, 1); });
  check_destroyed_while_running<plain_map>([](plain_map& c) {
    g_countdown < 0 ? static_cast<void>(c.try_emplace(1, 1)) : static_cast<void>(c.contains(1));
  });
  check<vector_ops>("fixed_vector");
  check<deque_ops>("fixed_deque");
  check<ring_ops>("ring_buffer");
  check<set_ops<metl::flat_set<element, 5>, true>>("flat_set");
  check<map_ops<metl::flat_map<element, element, 5>>>("flat_map");
  check<set_ops<metl::static_unordered_set<element, 5, hash_element>, false>>("static_unordered_set");
  check<map_ops<metl::static_unordered_map<element, element, 5, hash_element>>>("static_unordered_map");
  check<heap_ops>("fixed_priority_queue");
  return metl_test::exit_code();
}
