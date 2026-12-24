// The sequence containers stay whole whenever user code can look (#807).
//
// Runs every operation with a throw at every step, and calls back from every
// element destructor, as invariant_sweep_test does for the containers that
// order or hash their elements. These have no order to keep. What must hold:
//
//   - nothing is destroyed twice or leaked, whichever step throws;
//   - once the operation is over, size() counts exactly the live elements;
//   - a destructor never finds a destroyed element in either container, its own
//     included, and may remove elements from both or clear them;
//   - an insert at an end that throws leaves the contents unchanged;
//   - the container is still usable.
//
// A destructor that inserts is out of scope: the headers forbid it.

#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <type_traits>
#include <utility>

#include <metl/fixed_deque.hpp>
#include <metl/fixed_queue.hpp>
#include <metl/fixed_stack.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/ring_buffer.hpp>

#if METL_NO_EXCEPTIONS
int main() {
  return metl_test::skip("sequence_sweep_test", "needs exceptions");
}
#else

#include "sweep_element.hpp"

namespace {

using namespace sweep;  // NOLINT(google-build-using-namespace)

constexpr std::size_t kCapacity = 8;

// One vocabulary for the five: add at the back, remove one, see the elements.
template <typename C>
auto add(C& c, int id) -> decltype(c.emplace_back(id), void()) {
  (void)c.emplace_back(id);
}
template <typename T, std::size_t N>
void add(metl::fixed_queue<T, N>& c, int id) {
  (void)c.emplace(id);
}
template <typename T, std::size_t N>
void add(metl::fixed_stack<T, N>& c, int id) {
  (void)c.emplace(id);
}

template <typename T, std::size_t N>
void remove_one(metl::fixed_vector<T, N>& c) {
  (void)c.erase(c.begin());
}
template <typename T, std::size_t N>
void remove_one(metl::ring_buffer<T, N>& c) {
  c.pop_front();
}
template <typename T, std::size_t N>
void remove_one(metl::fixed_deque<T, N>& c) {
  c.pop_back();
}
template <typename T, std::size_t N>
void remove_one(metl::fixed_queue<T, N>& c) {
  c.pop();
}
template <typename T, std::size_t N>
void remove_one(metl::fixed_stack<T, N>& c) {
  c.pop();
}

template <typename C, typename F>
auto for_each(const C& c, F f) -> decltype(c.begin(), void()) {
  for (const auto& e : c) {
    f(e);
  }
}
// The adapters show only their ends.
template <typename T, std::size_t N, typename F>
void for_each(const metl::fixed_queue<T, N>& c, F f) {
  if (!c.empty()) {
    f(c.front());
    f(c.back());
  }
}
template <typename T, std::size_t N, typename F>
void for_each(const metl::fixed_stack<T, N>& c, F f) {
  if (!c.empty()) {
    f(c.top());
  }
}

template <typename C>
bool shows_only_the_living(const C& c) {
  bool all = true;
  for_each(c, [&all](const auto& e) { all = all && e.ticket < kTickets && g_taken[e.ticket]; });
  return all;
}

using contents = std::array<int, kCapacity + 1>;
template <typename C>
contents ids(const C& c) {
  contents seen{};
  std::size_t n = 0;
  for_each(c, [&](const auto& e) { seen[n++] = e.id; });
  seen[kCapacity] = static_cast<int>(c.size());
  return seen;
}

template <typename C>
C& watched(int which) {
  static C containers[2];
  return containers[which];
}

enum class callback { none, look, remove_one, clear };
int g_broken_looks = 0;

callback g_callback = callback::none;

template <typename C>
void on_end(int) {
  const int countdown = std::exchange(g_countdown, -1);
  void (*const hook)(int) = std::exchange(g_on_end, nullptr);
  for (int which = 0; which < 2; ++which) {
    C& c = watched<C>(which);
    if (!shows_only_the_living(c)) {
      // Removing from it as well could loop for ever over a size that wrapped.
      ++g_broken_looks;
      continue;
    }
    if (g_callback == callback::remove_one) {
      if (!c.empty()) {
        remove_one(c);
      }
    } else if (g_callback == callback::clear) {
      c.clear();
    }
  }
  g_on_end = hook;
  g_countdown = countdown;
}

enum class on_throw { valid, unchanged };

// Runs `operation(a, b)` on containers of five and three elements with the n-th
// step throwing, for every n until it gets through.
// A plain function pointer: one copy of this per container, not per operation.
template <typename C>
using operation_on = void (*)(C&, C&);

template <typename C>
void sweep_with(
    callback what, const char* container, const char* name, on_throw promise, operation_on<C> operation) {
  static const char* const callbacks[] = {"none", "look", "remove one", "clear"};
  void (*const hook)(int) = what == callback::none ? nullptr : &on_end<C>;
  g_callback = what;
  bool threw = true;
  int step = 0;
  int miscounted = 0;
  int changed = 0;
  int unusable = 0;
  g_broken_looks = 0;
  g_mistakes = 0;
  for (; threw && step < 400; ++step) {
    threw = false;
    C& a = watched<C>(0);
    C& b = watched<C>(1);
    // Not from slot 0, so a ring wraps.
    for (int i = 0; i < 5; ++i) {
      add(a, 0);
    }
    a.clear();
    for (int id = 1; id <= 5; ++id) {
      add(a, id * 10);
    }
    for (int id = 6; id <= 8; ++id) {
      add(b, id * 10);
    }
    const contents before = ids(a);
    g_on_end = hook;
    g_countdown = step;
    try {
      operation(a, b);
    } catch (int) {
      threw = true;
    }
    g_countdown = -1;
    g_on_end = nullptr;
    miscounted += a.size() + b.size() == alive() ? 0 : 1;
    if (threw && promise == on_throw::unchanged && what == callback::none) {
      changed += ids(a) == before ? 0 : 1;
    }
    a.clear();
    add(a, 1);
    unusable += a.size() == 1 && shows_only_the_living(a) ? 0 : 1;
    a.clear();
    b.clear();
    retire_the_rest();
  }
  if (threw || miscounted + changed + unusable + g_broken_looks + g_mistakes != 0) {
    std::fprintf(stderr,
                 "  %s, %s, callback %s: %d steps; %d miscounted; %d changed; %d unusable; %d broken looks; "
                 "%d destroyed twice or leaked%s\n",
                 container,
                 name,
                 callbacks[static_cast<int>(what)],
                 step,
                 miscounted,
                 changed,
                 unusable,
                 g_broken_looks,
                 g_mistakes,
                 threw ? "; never got through" : "");
    CHECK(false);
  }
}

template <typename C>
void sweep_but_clear(const char* container, const char* name, on_throw promise, operation_on<C> operation) {
  sweep_with<C>(callback::none, container, name, promise, operation);
  sweep_with<C>(callback::look, container, name, promise, operation);
  // METL_HARDENING_DEBUG stops at a removal while elements relocate (#843);
  // element_code_test.cpp sweeps that level.
  if constexpr (METL_HARDENING < METL_HARDENING_DEBUG) {
    sweep_with<C>(callback::remove_one, container, name, promise, operation);
  }
}
template <typename C>
void sweep_one(const char* container, const char* name, on_throw promise, operation_on<C> operation) {
  sweep_but_clear<C>(container, name, promise, operation);
  if constexpr (METL_HARDENING < METL_HARDENING_DEBUG) {
    sweep_with<C>(callback::clear, container, name, promise, operation);
  }
}

// What all five do.
template <typename C>
void sweep_common(const char* name) {
  constexpr on_throw valid = on_throw::valid;
  using e = typename C::value_type;
  sweep_one<C>(name, "copy construct", valid, [](C& a, C&) { const C copy(a); });
  sweep_one<C>(name, "move construct", valid, [](C& a, C&) { const C taken(std::move(a)); });
  sweep_one<C>(name, "copy assign", valid, [](C& a, C& b) { a = b; });
  sweep_one<C>(name, "copy assign longer", valid, [](C& a, C& b) { b = a; });
  sweep_one<C>(name, "move assign", valid, [](C& a, C& b) { a = std::move(b); });
  sweep_one<C>(name, "move assign longer", valid, [](C& a, C& b) { b = std::move(a); });
  sweep_one<C>(name, "swap", valid, [](C& a, C& b) { a.swap(b); });
  sweep_one<C>(name, "std-style swap", valid, [](C& a, C& b) {
    using std::swap;
    swap(b, a);
  });
  sweep_one<C>(name, "clear", valid, [](C& a, C&) { a.clear(); });
  sweep_one<C>(name, "remove one", valid, [](C& a, C&) { remove_one(a); });
  sweep_one<C>(name, "add in place", on_throw::unchanged, [](C& a, C&) {
    tick();
    add(a, 99);
  });
  if constexpr (std::is_same_v<C, metl::fixed_queue<e, kCapacity>> ||
                std::is_same_v<C, metl::fixed_stack<e, kCapacity>>) {
    sweep_one<C>(name, "push copy", on_throw::unchanged, [](C& a, C&) {
      const e value(99);
      (void)a.push(value);
    });
    sweep_one<C>(name, "try_push move", on_throw::unchanged, [](C& a, C&) { (void)a.try_push(e(99)); });
  } else {
    sweep_one<C>(name, "push_back copy", on_throw::unchanged, [](C& a, C&) {
      const e value(99);
      (void)a.push_back(value);
    });
    sweep_one<C>(
        name, "try_push_back move", on_throw::unchanged, [](C& a, C&) { (void)a.try_push_back(e(99)); });
  }
}

// erase() returns a position in the vector as the destructors left it (#795).
int g_bad_positions = 0;
template <typename C>
void in_range(C& c, typename C::iterator pos) {
  g_bad_positions += pos >= c.begin() && pos <= c.end() ? 0 : 1;
}

template <typename C>
void sweep_vector(const char* name) {
  constexpr on_throw valid = on_throw::valid;
  using e = typename C::value_type;
  sweep_one<C>(name, "erase first", valid, [](C& a, C&) { in_range(a, a.erase(a.begin())); });
  sweep_one<C>(name, "erase last", valid, [](C& a, C&) { in_range(a, a.erase(a.end() - 1)); });
  sweep_one<C>(
      name, "erase range", valid, [](C& a, C&) { in_range(a, a.erase(a.begin() + 1, a.begin() + 3)); });
  sweep_one<C>(name, "erase tail", valid, [](C& a, C&) { in_range(a, a.erase(a.begin() + 2, a.end())); });
  CHECK_EQ(g_bad_positions, 0);
  sweep_one<C>(name, "emplace first", valid, [](C& a, C&) { (void)a.emplace(a.begin(), 99); });
  sweep_one<C>(name, "insert middle", valid, [](C& a, C&) {
    const e value(99);
    (void)a.insert(a.begin() + 2, value);
  });
  sweep_one<C>(name, "insert own element", valid, [](C& a, C&) { (void)a.insert(a.begin(), a.back()); });
  // Not with a destructor that clears: a copied element ends a temporary at each
  // step, and the next position is then past the end, a hard stop (#816).
  sweep_but_clear<C>(name, "insert count", valid, [](C& a, C&) {
    const e value(99);
    (void)a.insert(a.begin() + 1, 3, value);
  });
  // The range is outside both containers: a destructor that removed elements
  // from it would be the caller's mistake, not the vector's.
  sweep_but_clear<C>(name, "insert range", valid, [](C& a, C&) {
    static constexpr std::array<int, 3> source = {60, 70, 80};
    (void)a.insert(a.begin() + 1, source.begin(), source.end());
  });
  sweep_one<C>(name, "shrink", valid, [](C& a, C&) { a.resize(2, e(99)); });
  sweep_one<C>(name, "grow", valid, [](C& a, C&) { a.resize(8, e(99)); });
  sweep_one<C>(name, "assign count", valid, [](C& a, C&) { a.assign(3, a[0]); });
  sweep_one<C>(name, "assign range", valid, [](C& a, C&) {
    static constexpr std::array<int, 3> source = {60, 70, 80};
    a.assign(source.begin(), source.end());
  });
  sweep_one<C>(name, "erase_if", valid, [](C& a, C&) {
    (void)metl::erase_if(a, [](const e& x) {
      tick();
      return x.id % 20 == 0;
    });
  });
}

template <typename E>
void sweep_sequences(const char* moves) {
  std::printf("elements whose move %s\n", moves);
  using vector = metl::fixed_vector<E, kCapacity>;
  using ring = metl::ring_buffer<E, kCapacity>;
  using deque = metl::fixed_deque<E, kCapacity>;
  sweep_common<vector>("fixed_vector");
  sweep_vector<vector>("fixed_vector");
  sweep_common<ring>("ring_buffer");
  sweep_one<ring>("ring_buffer", "push_overwrite when full", on_throw::valid, [](ring& a, ring&) {
    while (!a.full()) {
      add(a, 70);
    }
    (void)a.push_overwrite(a.front());
  });
  sweep_common<deque>("fixed_deque");
  sweep_one<deque>("fixed_deque", "pop_front", on_throw::valid, [](deque& a, deque&) { a.pop_front(); });
  sweep_one<deque>("fixed_deque", "push_front copy", on_throw::unchanged, [](deque& a, deque&) {
    const E value(99);
    (void)a.push_front(value);
  });
  sweep_one<deque>("fixed_deque", "try_push_front move", on_throw::unchanged, [](deque& a, deque&) {
    (void)a.try_push_front(E(99));
  });
  sweep_common<metl::fixed_queue<E, kCapacity>>("fixed_queue");
  sweep_common<metl::fixed_stack<E, kCapacity>>("fixed_stack");
}

}  // namespace

int main() {
  sweep_sequences<element<true>>("may throw");
  sweep_sequences<element<false>>("cannot throw");
  sweep_sequences<copied_element>("is a copy");
  return metl_test::exit_code();
}

#endif  // METL_NO_EXCEPTIONS
