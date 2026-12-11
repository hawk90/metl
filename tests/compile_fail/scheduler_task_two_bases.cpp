// EXPECT-ERROR: a task derived from both stepper and protothread has no single address
//
// detach(task) looks a task up by its stepper or its protothread subobject,
// whichever the typed attach stored. A class with both bases has two
// candidate addresses, so detach could miss the one attach used.

#include <metl/coro/protothread.hpp>
#include <metl/coro/scheduler.hpp>
#include <metl/coro/stepper.hpp>

struct protothread_task : metl::coro::protothread {
  bool run() noexcept { return true; }
};

struct both : metl::coro::stepper, metl::coro::protothread {
  metl::coro::step_result step() noexcept override { return metl::coro::step_result::done; }
  bool run() noexcept { return true; }
};

inline bool control() {
  metl::coro::scheduler<1> s;
  protothread_task t;
  return s.try_attach_protothread(t) && s.detach(t);
}

#ifdef METL_COMPILE_FAIL
inline bool attaches_a_task_with_both_bases() {
  metl::coro::scheduler<1> s;
  both t;
  return s.try_attach_protothread(t);
}
#endif
