// The types whose address something else holds are neither copyable nor
// movable (#319):
//
//   * event_dispatcher: a copy kept the listeners the source later
//     unsubscribed, and handed out ids that named unrelated listeners;
//   * fsm: its hooks and actions are delegates bound to the owner, which a
//     copy or move of the owner would keep calling;
//   * coro::stepper and coro::protothread: a scheduler holds the task's
//     address, so a moved task left it dangling (use-after-free) and resumed
//     twice from the same point.
//
// So a class that holds one of them is pinned too. Deriving a task from
// stepper or protothread must not bring the operations back.

#include "metl_check.hpp"

#include <type_traits>

#include <metl/coro/protothread.hpp>
#include <metl/coro/stepper.hpp>
#include <metl/event_dispatcher.hpp>
#include <metl/fsm.hpp>

namespace {

template <typename T>
constexpr bool immovable = !std::is_copy_constructible_v<T> && !std::is_copy_assignable_v<T> &&
                           !std::is_move_constructible_v<T> && !std::is_move_assignable_v<T>;

enum class state : unsigned char { idle, busy };
enum class event : unsigned char { go, stop };

static_assert(immovable<metl::event_dispatcher<void(int), 4>>, "event_dispatcher is immovable");
static_assert(immovable<metl::event_dispatcher<void(int), 0>>, "the zero-capacity dispatcher too");
static_assert(immovable<metl::fsm<state, event, 2>>, "fsm is immovable");
static_assert(immovable<metl::fsm<state, event, 2, 1, 1>>, "fsm with hooks is immovable");
static_assert(immovable<metl::coro::stepper>, "stepper is immovable");
static_assert(immovable<metl::coro::protothread>, "protothread is immovable");

struct stepper_task : metl::coro::stepper {
  metl::coro::step_result step() noexcept override { return metl::coro::step_result::done; }
};
struct protothread_task : metl::coro::protothread {};
struct owner {
  metl::event_dispatcher<void(int), 2> events;
  stepper_task task;
};

static_assert(immovable<stepper_task>, "a derived stepper does not regain moves");
static_assert(immovable<protothread_task>, "a derived protothread does not regain moves");
static_assert(immovable<owner>, "a class holding one is pinned too");

}  // namespace

int main() {
  // Still default-constructible in place, which is how they are used.
  metl::event_dispatcher<void(int), 2> d;
  CHECK(d.size() == 0u);
  stepper_task t;
  CHECK(t.step() == metl::coro::step_result::done);
  return metl_test::exit_code();
}
