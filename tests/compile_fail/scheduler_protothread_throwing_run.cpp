// EXPECT-ERROR: a protothread's run() must be noexcept
//
// The scheduler calls run() from a noexcept poll, so a run() that throws
// terminates the program. It used to compile anyway (#164).

#include <metl/coro/protothread.hpp>
#include <metl/coro/scheduler.hpp>

struct quiet : metl::coro::protothread {
  bool run() noexcept { return true; }
};

struct loud : metl::coro::protothread {
  bool run() { return true; }
};

inline void control() {
  metl::coro::scheduler<1> s;
  quiet t;
  s.attach_protothread(t);
}

#ifdef METL_COMPILE_FAIL
inline void attaches_a_throwing_run() {
  metl::coro::scheduler<1> s;
  loud t;
  s.attach_protothread(t);
}
#endif
