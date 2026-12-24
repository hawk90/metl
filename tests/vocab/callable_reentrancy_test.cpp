// fixed_function / fixed_any_invocable when the stored target reaches back
// into the wrapper holding it.
//
//   * Assignment ran reset() and then constructed from the argument. A stage
//     that replaces itself with a member it carries (`slot = next_;`) passed a
//     reference into the target being destroyed, so the next stage was copied
//     from a dead object: it ran with v = -999 where std::function gives 42.
//     The new target is now built before the old one is released.
//   * reset() destroyed the target and only then marked the wrapper empty, so a
//     target whose destructor reset the wrapper destroyed itself twice.

#include "metl_check.hpp"

#include <metl/fixed_function.hpp>

namespace {

struct next_stage {
  int value;
  explicit next_stage(int v) noexcept : value(v) {}
  next_stage(const next_stage&) noexcept = default;
  next_stage(next_stage&&) noexcept = default;
  next_stage& operator=(const next_stage&) noexcept = default;
  next_stage& operator=(next_stage&&) noexcept = default;
  // Scribbles on destruction, so a copy made from a destroyed stage shows.
  ~next_stage() { value = -999; }
  int operator()() const noexcept { return value; }
};

metl::fixed_function<int(), 32>& pipeline() {
  static metl::fixed_function<int(), 32> slot;
  return slot;
}

struct first_stage {
  next_stage next{42};
  int operator()() noexcept {
    pipeline() = next;  // replaces the target that is running
    return 0;
  }
};

metl::fixed_any_invocable<int(), 32>& invocable_pipeline() {
  static metl::fixed_any_invocable<int(), 32> slot;
  return slot;
}

struct first_invocable_stage {
  next_stage next{7};
  int operator()() noexcept {
    invocable_pipeline() = static_cast<next_stage&&>(next);
    return 0;
  }
};

int g_destroyed = 0;

struct resets_on_destroy {
  bool armed = true;
  resets_on_destroy() = default;
  resets_on_destroy(const resets_on_destroy&) noexcept = default;
  resets_on_destroy(resets_on_destroy&& other) noexcept : armed(other.armed) { other.armed = false; }
  ~resets_on_destroy() {
    if (armed) {
      ++g_destroyed;
      pipeline().reset();  // the wrapper must already be empty
    }
  }
  int operator()() const noexcept { return 1; }
};

// A target whose destructor stores another target in the wrapper it leaves (#833).
int g_live = 0;

template <typename Wrapper>
struct refills_on_destroy {
  static Wrapper* wrapper;
  static bool armed;
  int value;

  explicit refills_on_destroy(int v) noexcept : value(v) { ++g_live; }
  refills_on_destroy(const refills_on_destroy& other) noexcept : value(other.value) { ++g_live; }
  refills_on_destroy(refills_on_destroy&& other) noexcept : value(other.value) {
    ++g_live;
    other.value = 0;
  }
  refills_on_destroy& operator=(const refills_on_destroy&) = delete;
  refills_on_destroy& operator=(refills_on_destroy&&) = delete;
  ~refills_on_destroy() {
    --g_live;
    if (armed && value == 1) {
      armed = false;
      *wrapper = refills_on_destroy(9);
    }
  }
  int operator()() const noexcept { return value; }
};
template <typename Wrapper>
Wrapper* refills_on_destroy<Wrapper>::wrapper = nullptr;
template <typename Wrapper>
bool refills_on_destroy<Wrapper>::armed = false;

// `assign` puts a new target, whose call gives 2, over one that refills.
template <typename Wrapper, typename Assign>
void refill_is_destroyed(Assign assign) {
  using target = refills_on_destroy<Wrapper>;
  g_live = 0;
  // Static, not automatic: the target reaches it through a global pointer.
  static Wrapper slot;
  target::wrapper = &slot;
  slot = target(1);
  target::armed = true;
  assign(slot);
  CHECK(!target::armed);
  CHECK_EQ(slot(), 2);
  slot = nullptr;
  CHECK_EQ(g_live, 0);
}

void refilled_target_does_not_leak() {
  using function = metl::fixed_function<int(), 32>;
  using invocable = metl::fixed_any_invocable<int(), 32>;
  refill_is_destroyed<function>([](function& slot) { slot = refills_on_destroy<function>(2); });
  refill_is_destroyed<function>([](function& slot) {
    const function other(refills_on_destroy<function>(2));
    slot = other;
  });
  refill_is_destroyed<function>([](function& slot) {
    function other(refills_on_destroy<function>(2));
    slot = static_cast<function&&>(other);
  });
  refill_is_destroyed<invocable>([](invocable& slot) { slot = refills_on_destroy<invocable>(2); });
  refill_is_destroyed<invocable>([](invocable& slot) {
    invocable other(refills_on_destroy<invocable>(2));
    slot = static_cast<invocable&&>(other);
  });
}

}  // namespace

int main() {
  refilled_target_does_not_leak();

  // Self-replacement from inside the running target.
  pipeline() = first_stage{};
  CHECK_EQ(pipeline()(), 0);
  CHECK_EQ(pipeline()(), 42);

  invocable_pipeline() = first_invocable_stage{};
  CHECK_EQ(invocable_pipeline()(), 0);
  CHECK_EQ(invocable_pipeline()(), 7);

  // A target whose destructor resets the wrapper holding it.
  pipeline() = resets_on_destroy{};
  g_destroyed = 0;
  pipeline().reset();
  CHECK_EQ(g_destroyed, 1);
  CHECK(!pipeline().has_value());

  return metl_test::exit_code();
}
