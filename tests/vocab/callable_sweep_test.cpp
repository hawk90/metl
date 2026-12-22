// fixed_function and fixed_any_invocable hold what they say they hold (#810).
//
// The stored callable is the element. Every operation runs, from every pair of
// starting states, with a throw at every step and a destructor that looks at
// both wrappers or resets them. What must hold:
//
//   - no target is destroyed twice, leaked or used after its end;
//   - a wrapper has a value exactly when a living target is in it, also to a
//     destructor that looks, and a call reaches that target;
//   - a throw leaves the target as it was, except where fixed_function
//     documents an empty wrapper: copy assignment.
//
// A target must move without throwing, so only a copy throws. One kind of
// target moves by a copy that does not throw: the original then ends as a real
// target, whose destructor calls back, where the other leaves a shell.

#include "metl_check.hpp"

#include <cstddef>
#include <cstdio>
#include <new>
#include <type_traits>
#include <utility>

#include <metl/fixed_function.hpp>

#if METL_NO_EXCEPTIONS
int main() {
  return metl_test::skip("callable_sweep_test", "needs exceptions");
}
#else

#include "sweep_element.hpp"

namespace {

using namespace sweep;  // NOLINT(google-build-using-namespace)

// A call answers with the target's id, or with kDead if the target has ended.
constexpr int kDead = -2;

template <bool LeavesShell>
struct target {
  int id;
  std::size_t ticket;

  explicit target(int i) noexcept : id(i), ticket(take_ticket()) {}
  target(const target& other) : id(other.id), ticket(0) {
    must_live(other.ticket);
    tick();
    ticket = take_ticket();
  }
  target(target&& other) noexcept : id(other.id), ticket(take_ticket()) {
    must_live(other.ticket);
    if (LeavesShell) {
      other.id = kMovedFrom;
    }
  }
  target& operator=(const target&) = delete;
  target& operator=(target&&) = delete;
  ~target() {
    give_back(ticket);
    if (id != kMovedFrom && g_on_end != nullptr) {
      g_on_end(id);
    }
  }
  int operator()() const { return g_taken[ticket] ? id : kDead; }
};

constexpr std::size_t kRoom = sizeof(target<true>);
using function = metl::fixed_function<int(), kRoom>;
using invocable = metl::fixed_any_invocable<int(), kRoom>;

template <typename W>
W& watched(int which) {
  static W wrappers[2];
  return wrappers[which];
}

constexpr int kEmpty = 0;
template <typename W>
int held(W& w) {
  return w.has_value() ? w() : kEmpty;
}

enum class callback { none, look, reset };
int g_broken_looks = 0;
bool g_reset_too = false;

template <typename W>
void on_end(int) {
  const int countdown = std::exchange(g_countdown, -1);
  void (*const hook)(int) = std::exchange(g_on_end, nullptr);
  for (int which = 0; which < 2; ++which) {
    W& w = watched<W>(which);
    g_broken_looks += held(w) == kDead ? 1 : 0;
    if (g_reset_too) {
      w.reset();
    }
  }
  g_on_end = hook;
  g_countdown = countdown;
}

enum class on_throw { unchanged, empty };

template <typename W>
using operation_on = void (*)(W&, W&);

template <typename W, typename T>
void sweep_with(callback what,
                const char* type,
                const char* name,
                int from,
                on_throw promise,
                operation_on<W> operation) {
  static const char* const callbacks[] = {"none", "look", "reset"};
  const bool a_engaged = from / 2 == 0;
  const bool b_engaged = from % 2 == 0;
  int miscounted = 0;
  int changed = 0;
  int unusable = 0;
  int step = 0;
  bool threw = true;
  g_broken_looks = 0;
  g_mistakes = 0;
  g_reset_too = what == callback::reset;
  W& a = watched<W>(0);
  W& b = watched<W>(1);
  for (; threw && step < 50; ++step) {
    threw = false;
    if (a_engaged) {
      a = T(10);
    }
    if (b_engaged) {
      b = T(20);
    }
    g_on_end = what == callback::none ? nullptr : &on_end<W>;
    g_countdown = step;
    try {
      operation(a, b);
    } catch (int) {
      threw = true;
    }
    g_countdown = -1;
    g_on_end = nullptr;
    const std::size_t engaged = (a.has_value() ? 1U : 0U) + (b.has_value() ? 1U : 0U);
    miscounted += engaged == alive() && held(a) != kDead && held(b) != kDead ? 0 : 1;
    if (threw && what != callback::reset) {
      const int kept = a_engaged ? 10 : kEmpty;
      changed += held(a) == (promise == on_throw::empty ? kEmpty : kept) ? 0 : 1;
      changed += held(b) == (b_engaged ? 20 : kEmpty) ? 0 : 1;
    }
    a = T(1);
    unusable += held(a) == 1 ? 0 : 1;
    a.reset();
    b.reset();
    retire_the_rest();
  }
  if (threw || miscounted + changed + unusable + g_broken_looks + g_mistakes != 0) {
    std::fprintf(stderr,
                 "  %s, %s, from %d/%d, callback %s: %d steps; %d miscounted; %d changed; %d unusable; "
                 "%d broken looks; %d destroyed twice or leaked\n",
                 type,
                 name,
                 a_engaged ? 1 : 0,
                 b_engaged ? 1 : 0,
                 callbacks[static_cast<int>(what)],
                 step,
                 miscounted,
                 changed,
                 unusable,
                 g_broken_looks,
                 g_mistakes);
    CHECK(false);
  }
}

template <typename W, typename T>
void sweep_one(const char* type, const char* name, on_throw promise, operation_on<W> operation) {
  for (int from = 0; from < 4; ++from) {
    for (const callback what : {callback::none, callback::look, callback::reset}) {
      sweep_with<W, T>(what, type, name, from, promise, operation);
    }
  }
}

template <typename W, typename T>
void sweep_wrapper(const char* type) {
  constexpr on_throw kept = on_throw::unchanged;
  if constexpr (std::is_copy_constructible_v<W>) {
    sweep_one<W, T>(type, "copy", kept, [](W& a, W&) { const W c(a); });
    // Nothing is copied, and nothing throws, when b is empty.
    sweep_one<W, T>(type, "copy assign", on_throw::empty, [](W& a, W& b) { a = b; });
  }
  sweep_one<W, T>(type, "move", kept, [](W&, W& b) { const W c(std::move(b)); });
  sweep_one<W, T>(type, "move assign", kept, [](W& a, W& b) { a = std::move(b); });
  sweep_one<W, T>(type, "assign target", kept, [](W& a, W&) { a = T(30); });
  sweep_one<W, T>(type, "assign copy of target", kept, [](W& a, W&) {
    const T t(30);
    a = t;
  });
  sweep_one<W, T>(type, "assign()", kept, [](W& a, W&) {
    const T t(30);
    a.assign(t);
  });
  sweep_one<W, T>(type, "construct from target", kept, [](W&, W&) {
    const T t(30);
    const W c(t);
  });
  sweep_one<W, T>(type, "assign nullptr", kept, [](W& a, W&) { a = nullptr; });
  sweep_one<W, T>(type, "reset", kept, [](W& a, W&) { a.reset(); });
  sweep_one<W, T>(type, "swap", kept, [](W& a, W& b) { a.swap(b); });
}

}  // namespace

int main() {
  sweep_wrapper<function, target<true>>("fixed_function");
  sweep_wrapper<function, target<false>>("fixed_function, moves by copy");
  sweep_wrapper<invocable, target<true>>("fixed_any_invocable");
  sweep_wrapper<invocable, target<false>>("fixed_any_invocable, moves by copy");
  return metl_test::exit_code();
}

#endif  // METL_NO_EXCEPTIONS
