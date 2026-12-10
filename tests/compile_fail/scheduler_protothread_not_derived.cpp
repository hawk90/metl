// EXPECT-ERROR: attach_protothread takes a class derived from metl::coro::protothread
//
// attach_protothread used to take any type with a `bool run()`, so a class
// that merely looked like a protothread attached, and nothing checked its
// convention (#164).

#include <metl/coro/protothread.hpp>
#include <metl/coro/scheduler.hpp>

struct derived : metl::coro::protothread {
  bool run() noexcept { return true; }
};

struct look_alike {
  bool run() noexcept { return true; }
};

inline bool control() {
  metl::coro::scheduler<1> s;
  derived t;
  return s.try_attach_protothread(t);
}

#ifdef METL_COMPILE_FAIL
inline bool attaches_a_look_alike() {
  metl::coro::scheduler<1> s;
  look_alike t;
  return s.try_attach_protothread(t);
}
#endif
