// optional and expected name the member that is alive, whichever step throws (#808).
//
// Runs every operation, from every pair of starting states, with a throw at
// every step and a look from every element destructor. What must hold:
//
//   - nothing is destroyed twice or leaked;
//   - the state names exactly the member that is alive, also to a destructor
//     that looks, and after a throw;
//   - an expected that throws is as it was;
//   - the object is still usable.
//
// Each runs twice: once with a single throw, and once where every later step
// throws too. Then undoing a switch can fail, and an expected must stop the
// program there (a pinned member stops sooner: see sweep_pinned). A trip leaves
// that expected half switched, so the objects live in storage that nothing
// destroys by itself.
//
// A destructor may reset an optional. It must not change the expected that
// holds it (expected_reentrancy_test), so there it only looks.

#include "assert_trip.hpp"
#include "metl_check.hpp"

#include <cstddef>
#include <cstdio>
#include <new>
#include <type_traits>
#include <utility>

#include <metl/expected.hpp>
#include <metl/in_place.hpp>
#include <metl/optional.hpp>

#if METL_NO_EXCEPTIONS
int main() {
  return metl_test::skip("engaged_sweep_test", "needs exceptions");
}
#else

#include "sweep_element.hpp"

namespace {

using namespace sweep;  // NOLINT(google-build-using-namespace)

// Can be neither copied nor moved, and its constructor throws.
struct pinned_element {
  int id;
  std::size_t ticket = 0;
  explicit pinned_element(int i) : id(i) {
    tick();
    ticket = take_ticket();
  }
  pinned_element(const pinned_element&) = delete;
  pinned_element& operator=(const pinned_element&) = delete;
  ~pinned_element() {
    give_back(ticket);
    if (g_on_end != nullptr) {
      g_on_end(id);
    }
  }
};

// What an object says it holds.
struct view {
  bool has_value;
  int members;
  int id;
  bool live;
};
template <typename U>
view view_of(bool has_value, const U& member) {
  return {has_value, 1, member.id, g_taken[member.ticket]};
}
template <typename T>
view look_at(const metl::optional<T>& o) {
  return o.has_value() ? view_of(true, *o) : view{false, 0, 0, true};
}
template <typename T, typename E>
view look_at(const metl::expected<T, E>& e) {
  return e.has_value() ? view_of(true, *e) : view_of(false, e.error());
}
template <typename E>
view look_at(const metl::expected<void, E>& e) {
  return e.has_value() ? view{true, 0, 0, true} : view_of(false, e.error());
}
bool same(const view& x, const view& y) {
  return x.has_value == y.has_value && x.members == y.members && x.id == y.id;
}

template <typename T>
void start_as(void* at, metl::optional<T>*, bool has_value, int id) {
  auto* o = ::new (at) metl::optional<T>();
  if (has_value) {
    (void)o->emplace(id);
  }
}
template <typename T, typename E>
void start_as(void* at, metl::expected<T, E>*, bool has_value, int id) {
  if (has_value) {
    if constexpr (std::is_void_v<T>) {
      ::new (at) metl::expected<T, E>();
    } else {
      ::new (at) metl::expected<T, E>(metl::in_place, id);
    }
  } else {
    ::new (at) metl::expected<T, E>(metl::unexpect, id);
  }
}

template <typename C>
void* room(int which) {
  alignas(C) static unsigned char rooms[2][sizeof(C)];
  return rooms[which];
}
template <typename C>
C& watched(int which) {
  return *std::launder(static_cast<C*>(room<C>(which)));
}

int g_broken_looks = 0;
bool g_reset_too = false;

template <typename T>
void visit(metl::optional<T>& o) {
  g_broken_looks += look_at(o).live ? 0 : 1;
  if (g_reset_too) {
    o.reset();
  }
}
// has_value() false may also mean that neither member is alive right now.
template <typename T, typename E>
void visit(metl::expected<T, E>& e) {
  if (e.has_value()) {
    g_broken_looks += look_at(e).live ? 0 : 1;
  }
}

template <typename C>
void on_end(int) {
  const int countdown = std::exchange(g_countdown, -1);
  void (*const hook)(int) = std::exchange(g_on_end, nullptr);
  visit(watched<C>(0));
  visit(watched<C>(1));
  g_on_end = hook;
  g_countdown = countdown;
}

enum class callback { none, look, reset };
enum class on_throw { valid, target_unchanged, both_unchanged };
// When METL_HARDEN stops the program instead of letting the exception out.
enum class on_stop { never, if_undo_throws, if_it_throws };

template <typename C>
using operation_on = void (*)(C&, C&);

struct start {
  bool a;
  bool b;
};
constexpr start kStarts[] = {{true, true}, {true, false}, {false, true}, {false, false}};

struct tally {
  int stops = 0;
  int miscounted = 0;
  int changed = 0;
  int unusable = 0;
};

bool g_threw = false;

template <typename C>
bool stopped(operation_on<C> operation) {
  return metl_test::trips([operation] {
    try {
      operation(watched<C>(0), watched<C>(1));
    } catch (int) {
      g_threw = true;
    }
  });
}

// One run with the given step throwing. False once every step was got through.
template <typename C>
bool run_step(int step, callback what, start from, on_throw promise, operation_on<C> operation, tally& sum) {
  start_as(room<C>(0), static_cast<C*>(nullptr), from.a, 10);
  start_as(room<C>(1), static_cast<C*>(nullptr), from.b, 20);
  C& a = watched<C>(0);
  C& b = watched<C>(1);
  const view a_before = look_at(a);
  const view b_before = look_at(b);
  g_threw = false;
  g_reset_too = what == callback::reset;
  g_on_end = what == callback::none ? nullptr : &on_end<C>;
  g_countdown = step;
  const bool stop = stopped<C>(operation);
  g_countdown = -1;
  g_on_end = nullptr;
  if (stop) {
    ++sum.stops;
    abandon_the_rest();
    return true;
  }
  const view a_after = look_at(a);
  const view b_after = look_at(b);
  const bool counted = static_cast<std::size_t>(a_after.members + b_after.members) == alive();
  sum.miscounted += counted && a_after.live && b_after.live ? 0 : 1;
  if (g_threw && what != callback::reset) {
    sum.changed += promise == on_throw::valid || same(a_after, a_before) ? 0 : 1;
    sum.changed += promise != on_throw::both_unchanged || same(b_after, b_before) ? 0 : 1;
  }
  const bool threw = g_threw;
  if constexpr (std::is_void_v<typename C::value_type>) {
    a.emplace();
  } else {
    (void)a.emplace(1);
  }
  sum.unusable += look_at(a).has_value && look_at(a).live ? 0 : 1;
  a.~C();
  b.~C();
  retire_the_rest();
  return threw;
}

template <typename C>
void sweep_with(callback what,
                bool keep_throwing,
                const char* type,
                const char* name,
                start from,
                on_throw promise,
                on_stop stop,
                operation_on<C> operation) {
  static const char* const callbacks[] = {"none", "look", "reset"};
  tally sum;
  g_broken_looks = 0;
  g_mistakes = 0;
  g_keep_throwing = keep_throwing;
  int step = 0;
  while (step < 100 && run_step<C>(step, what, from, promise, operation, sum)) {
    ++step;
  }
  g_keep_throwing = false;
  const bool may_stop = stop == on_stop::if_it_throws || (keep_throwing && stop == on_stop::if_undo_throws);
  const bool wrong_stops = (sum.stops != 0) != may_stop;
  if (step == 100 || wrong_stops ||
      sum.miscounted + sum.changed + sum.unusable + g_broken_looks + g_mistakes != 0) {
    std::fprintf(stderr,
                 "  %s, %s, from %d/%d, callback %s, %s: %d steps; %d stops%s; %d miscounted; %d changed; "
                 "%d unusable; %d broken looks; %d destroyed twice or leaked\n",
                 type,
                 name,
                 from.a ? 1 : 0,
                 from.b ? 1 : 0,
                 callbacks[static_cast<int>(what)],
                 keep_throwing ? "keeps throwing" : "one throw",
                 step,
                 sum.stops,
                 wrong_stops ? " (wrong)" : "",
                 sum.miscounted,
                 sum.changed,
                 sum.unusable,
                 g_broken_looks,
                 g_mistakes);
    CHECK(false);
  }
}

template <typename C>
void sweep_one(const char* type,
               const char* name,
               start from,
               on_throw promise,
               on_stop stop,
               operation_on<C> operation) {
  for (const bool keep_throwing : {false, true}) {
    sweep_with<C>(callback::none, keep_throwing, type, name, from, promise, stop, operation);
    sweep_with<C>(callback::look, keep_throwing, type, name, from, promise, stop, operation);
    if constexpr (metl::detail::is_metl_optional<C>::value) {
      sweep_with<C>(callback::reset, keep_throwing, type, name, from, promise, stop, operation);
    }
  }
}

template <typename U>
constexpr bool move_throws = !std::is_nothrow_move_constructible_v<U>;

// emplace may leave an optional empty when the last move throws, and a swap of
// two values is the element's own, so neither promises the old contents.
template <typename T>
void sweep_optional(const char* type) {
  using C = metl::optional<T>;
  constexpr on_throw valid = on_throw::valid;
  constexpr on_throw kept = on_throw::target_unchanged;
  constexpr on_stop never = on_stop::never;
  for (const start from : kStarts) {
    sweep_one<C>(type, "copy", from, on_throw::both_unchanged, never, [](C& a, C&) { const C c(a); });
    sweep_one<C>(type, "move", from, kept, never, [](C&, C& b) { const C c(std::move(b)); });
    sweep_one<C>(type, "copy assign", from, on_throw::both_unchanged, never, [](C& a, C& b) { a = b; });
    sweep_one<C>(type, "move assign", from, kept, never, [](C& a, C& b) { a = std::move(b); });
    sweep_one<C>(type, "assign value", from, kept, never, [](C& a, C&) { a = T(30); });
    sweep_one<C>(type, "assign nullopt", from, valid, never, [](C& a, C&) { a = metl::nullopt; });
    sweep_one<C>(type, "reset", from, valid, never, [](C& a, C&) { a.reset(); });
    sweep_one<C>(type, "emplace", from, valid, never, [](C& a, C&) { (void)a.emplace(30); });
    sweep_one<C>(type, "emplace copy", from, valid, never, [](C& a, C&) {
      const T value(30);
      (void)a.emplace(value);
    });
    sweep_one<C>(type, "swap", from, valid, never, [](C& a, C& b) { a.swap(b); });
  }
}

template <typename T, typename E>
void sweep_expected(const char* type) {
  using C = metl::expected<T, E>;
  constexpr on_throw kept = on_throw::target_unchanged;
  constexpr on_throw both = on_throw::both_unchanged;
  constexpr on_stop never = on_stop::never;
  // A switch sets the old member aside only when the new one's move can throw,
  // and fails to put it back only when its own can too.
  constexpr on_stop switching = move_throws<T> && move_throws<E> ? on_stop::if_undo_throws : never;
  for (const start from : kStarts) {
    const on_stop assigning = from.a == from.b ? never : switching;
    const on_stop to_value = from.a ? never : switching;
    const on_stop to_error = from.a ? switching : never;
    const on_stop new_value = from.a && move_throws<T> ? on_stop::if_undo_throws : to_value;
    const on_stop new_error = !from.a && move_throws<E> ? on_stop::if_undo_throws : to_error;
    sweep_one<C>(type, "copy", from, both, never, [](C& a, C&) { const C c(a); });
    sweep_one<C>(type, "move", from, kept, never, [](C&, C& b) { const C c(std::move(b)); });
    sweep_one<C>(type, "copy assign", from, both, assigning, [](C& a, C& b) { a = b; });
    sweep_one<C>(type, "move assign", from, kept, assigning, [](C& a, C& b) { a = std::move(b); });
    sweep_one<C>(type, "assign value", from, kept, to_value, [](C& a, C&) { a = T(30); });
    sweep_one<C>(
        type, "assign error", from, kept, to_error, [](C& a, C&) { a = metl::unexpected<E>(E(30)); });
    sweep_one<C>(type, "emplace", from, kept, new_value, [](C& a, C&) { (void)a.emplace(30); });
    sweep_one<C>(type, "emplace_error", from, kept, new_error, [](C& a, C&) { (void)a.emplace_error(30); });
    if constexpr (!move_throws<T> || !move_throws<E>) {
      const on_throw promise = from.a == from.b ? on_throw::valid : both;
      sweep_one<C>(type, "swap", from, promise, never, [](C& a, C& b) { a.swap(b); });
    }
  }
}

template <typename E>
void sweep_expected_void(const char* type) {
  using C = metl::expected<void, E>;
  constexpr on_throw kept = on_throw::target_unchanged;
  constexpr on_throw both = on_throw::both_unchanged;
  constexpr on_stop never = on_stop::never;
  for (const start from : kStarts) {
    const on_stop new_error = !from.a && move_throws<E> ? on_stop::if_undo_throws : never;
    const on_throw swapping = !from.a && !from.b ? on_throw::valid : both;
    sweep_one<C>(type, "copy", from, both, never, [](C& a, C&) { const C c(a); });
    sweep_one<C>(type, "move", from, kept, never, [](C&, C& b) { const C c(std::move(b)); });
    sweep_one<C>(type, "copy assign", from, both, never, [](C& a, C& b) { a = b; });
    sweep_one<C>(type, "move assign", from, kept, never, [](C& a, C& b) { a = std::move(b); });
    sweep_one<C>(type, "assign error", from, kept, never, [](C& a, C&) { a = metl::unexpected<E>(E(30)); });
    sweep_one<C>(type, "emplace", from, kept, never, [](C& a, C&) { a.emplace(); });
    sweep_one<C>(type, "emplace_error", from, kept, new_error, [](C& a, C&) { (void)a.emplace_error(30); });
    sweep_one<C>(type, "swap", from, swapping, never, [](C& a, C& b) { a.swap(b); });
  }
}

// Nothing can be built aside or set aside: replacing the member with another of
// its type stops when the constructor throws, and a switch puts the other back.
template <typename E>
void sweep_pinned(const char* type) {
  using O = metl::optional<pinned_element>;
  using C = metl::expected<pinned_element, E>;
  using V = metl::expected<void, pinned_element>;
  constexpr on_throw kept = on_throw::target_unchanged;
  constexpr on_stop undo = move_throws<E> ? on_stop::if_undo_throws : on_stop::never;
  for (const start from : kStarts) {
    const on_stop same_value = from.a ? on_stop::if_it_throws : undo;
    const on_stop same_error = from.a ? on_stop::never : on_stop::if_it_throws;
    sweep_one<O>(type, "optional emplace", from, on_throw::valid, on_stop::never, [](O& a, O&) {
      (void)a.emplace(30);
    });
    sweep_one<C>(type, "emplace", from, kept, same_value, [](C& a, C&) { (void)a.emplace(30); });
    sweep_one<V>(
        type, "void emplace_error", from, kept, same_error, [](V& a, V&) { (void)a.emplace_error(30); });
  }
}

}  // namespace

int main() {
  using moves = element<false>;
  using throws = element<true>;
  sweep_optional<throws>("optional, move throws");
  sweep_optional<moves>("optional, move does not throw");
  sweep_optional<copied_element>("optional, copied");

  sweep_expected<throws, throws>("expected, both moves throw");
  sweep_expected<throws, moves>("expected, value's move throws");
  sweep_expected<moves, throws>("expected, error's move throws");
  sweep_expected<moves, moves>("expected, no move throws");
  sweep_expected<copied_element, copied_element>("expected, copied");
  sweep_expected<copied_element, moves>("expected, copied value");
  sweep_expected<moves, copied_element>("expected, copied error");

  sweep_expected_void<throws>("expected<void>, move throws");
  sweep_expected_void<moves>("expected<void>, move does not throw");
  sweep_expected_void<copied_element>("expected<void>, copied");

  sweep_pinned<throws>("pinned, error's move throws");
  sweep_pinned<moves>("pinned, no move throws");
  return metl_test::exit_code();
}
#endif
