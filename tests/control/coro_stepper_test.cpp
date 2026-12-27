#include "metl_check.hpp"

#include <new>
#include <type_traits>
#include <utility>

#include <metl/coro/stepper.hpp>
#include <metl/object_pool.hpp>

namespace {

// Three-state stepper: read -> process -> done.
class three_state : public metl::coro::stepper {
 public:
  enum class state : unsigned char { read, process, finished };
  state s = state::read;
  int read_count = 0;
  int process_count = 0;
  int steps = 0;

  metl::coro::step_result step() noexcept override {
    ++steps;
    switch (s) {
      case state::read:
        ++read_count;
        s = state::process;
        return metl::coro::step_result::yield;
      case state::process:
        ++process_count;
        s = state::finished;
        return metl::coro::step_result::yield;
      case state::finished:
        return metl::coro::step_result::done;
    }
    return metl::coro::step_result::error;
  }

 protected:
  void on_reset() noexcept override {
    s = state::read;
    read_count = 0;
    process_count = 0;
    steps = 0;
  }
};

// Stepper that fails after one yield.
class failing_stepper : public metl::coro::stepper {
 public:
  int steps = 0;

  metl::coro::step_result step() noexcept override {
    ++steps;
    if (steps == 1) {
      return metl::coro::step_result::yield;
    }
    return metl::coro::step_result::error;
  }
};

// A stepper is never deleted through a pointer and never made with a plain
// `new` (#548): its class-scope operator delete is protected, which keeps the
// global one, and on newlib malloc, out of the image. Access checking is part
// of substitution, so these detect it without a compile-fail case. GCC makes an
// inaccessible operator delete a hard error even inside decltype, so the check
// runs under clang; GCC still rejects both forms, only not detectably here.
#if defined(__clang__)
template <typename P, typename = void>
struct can_delete : std::false_type {};
template <typename P>
struct can_delete<P, std::void_t<decltype(delete std::declval<P>())>> : std::true_type {};
template <typename T, typename = void>
struct can_plain_new : std::false_type {};
template <typename T>
struct can_plain_new<T, std::void_t<decltype(new T)>> : std::true_type {};
template <typename P, typename = void>
struct can_array_delete : std::false_type {};
template <typename P>
struct can_array_delete<P, std::void_t<decltype(delete[] std::declval<P>())>> : std::true_type {};
template <typename T, typename = void>
struct can_global_placement_new : std::false_type {};
template <typename T>
struct can_global_placement_new<T, std::void_t<decltype(::new (std::declval<void*>()) T)>> : std::true_type {
};

struct plain {};
static_assert(can_delete<plain*>::value && can_plain_new<plain>::value && can_array_delete<plain*>::value,
              "the detectors see a deletable type");
// Checked at run time, not by static_assert, so that a mutant which makes them
// compile fails the test instead of breaking the build.
constexpr bool heap_forms_rejected = !can_delete<metl::coro::stepper*>::value &&
                                     !can_delete<three_state*>::value && !can_plain_new<three_state>::value;
constexpr bool array_delete_rejected =
    !can_array_delete<metl::coro::stepper*>::value && !can_array_delete<three_state*>::value;
constexpr bool placement_allowed = can_global_placement_new<three_state>::value;
#else
constexpr bool heap_forms_rejected = true;
constexpr bool array_delete_rejected = true;
constexpr bool placement_allowed = true;
#endif

// `new T[n]` (#742). With exceptions on, the protected operator delete[]
// rejects it too: the new-expression looks it up to free the array if a
// constructor throws. Without exceptions nothing is looked up, so only the
// deleted operator new[] rejects it -- the case an embedded build is in, and
// the one this checks under QEMU. GCC with exceptions makes that lookup a hard
// error inside decltype, so it is the one combination left out.
#if defined(__clang__) || METL_NO_EXCEPTIONS
template <typename T, typename = void>
struct can_array_new : std::false_type {};
template <typename T>
struct can_array_new<T, std::void_t<decltype(new T[2])>> : std::true_type {};
struct plain_array {};
static_assert(can_array_new<plain_array>::value, "the detector sees an allocatable type");
constexpr bool array_new_rejected = !can_array_new<three_state>::value;
#else
constexpr bool array_new_rejected = true;
#endif

}  // namespace

int main() {
  // ---- three_state: full happy path --------------------------------------
  {
    three_state t;
    CHECK(!t.is_done());
    CHECK(!t.is_error());

    // First poll: read -> yield. Still running.
    CHECK(t.poll());
    CHECK_EQ(t.read_count, 1);
    CHECK_EQ(t.process_count, 0);

    // Second poll: process -> yield. Still running.
    CHECK(t.poll());
    CHECK_EQ(t.process_count, 1);

    // Third poll: finished -> done. Stops running.
    CHECK(!t.poll());
    CHECK(t.is_done());
    CHECK(!t.is_error());

    // Further polls are no-ops: they do not even reach step().
    CHECK(!t.poll());
    CHECK(t.is_done());
    CHECK_EQ(t.steps, 3);

    // reset() returns to the initial state.
    t.reset();
    CHECK(!t.is_done());
    CHECK(!t.is_error());
    CHECK_EQ(t.read_count, 0);
    CHECK_EQ(t.process_count, 0);

    // Drive through once more after reset.
    CHECK(t.poll());
    CHECK(t.poll());
    CHECK(!t.poll());
    CHECK(t.is_done());
  }

  // ---- failing_stepper: error path ---------------------------------------
  {
    failing_stepper f;
    // The first call yields.
    CHECK(f.poll());
    CHECK(!f.is_done());
    CHECK(!f.is_error());

    // The second call errors, and the stepper stops running.
    CHECK(!f.poll());
    CHECK(f.is_done());
    CHECK(f.is_error());

    // Once errored, further polls remain idle.
    CHECK(!f.poll());
    CHECK_EQ(f.steps, 2);

    // reset() clears both flags.
    f.reset();
    CHECK(!f.is_done());
    CHECK(!f.is_error());
  }

  // ---- storage a stepper may live in (#548) --------------------------------
  CHECK(heap_forms_rejected);  // `delete` and plain `new`
  CHECK(placement_allowed);
  CHECK(array_delete_rejected);  // `delete[]` (#742)
  CHECK(array_new_rejected);     // `new T[n]` (#742)
  // Its protected operator delete rejects `delete` and plain `new`; static,
  // automatic, pool and `::new` placement storage all still work.
  {
    static three_state in_static;
    CHECK(in_static.poll());
    metl::object_pool<three_state, 1> pool;
    three_state* pooled = pool.try_emplace();
    if (CHECK(pooled != nullptr)) {
      CHECK(pooled->poll());
      pool.destroy(pooled);
    }
    alignas(three_state) unsigned char buffer[sizeof(three_state)];
    three_state* placed = ::new (static_cast<void*>(buffer)) three_state;
    CHECK(placed->poll());
    placed->~three_state();
  }

  return metl_test::exit_code();
}
