// EXPECT-ERROR: is_attached takes the task, not a pointer to it
//
// detach and is_attached take the task by reference (#164). A pointer variable
// would otherwise bind to the reference as a task of pointer type, and the
// lookup would use the address of the pointer: is_attached answers false for
// a task that is attached.

#include <metl/coro/scheduler.hpp>
#include <metl/coro/stepper.hpp>

struct task : metl::coro::stepper {
  metl::coro::step_result step() noexcept override { return metl::coro::step_result::done; }
};

inline bool control() {
  metl::coro::scheduler<1> s;
  task t;
  s.attach_stepper(t);
  return s.is_attached(t);
}

#ifdef METL_COMPILE_FAIL
inline bool asks_through_a_pointer() {
  metl::coro::scheduler<1> s;
  task t;
  task* p = &t;
  s.attach_stepper(t);
  return s.is_attached(p);
}
#endif
