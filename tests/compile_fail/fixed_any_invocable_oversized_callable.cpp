// EXPECT-ERROR: callable is larger than the fixed_any_invocable Capacity
//
// The size of a callable is known at compile time, yet an oversized one used to
// be refused at run time: the converting constructor and assign asserted, and
// at METL_HARDENING=0 `f = big{}` silently kept the old target (#164). The
// constructor and operator= now drop out of overload resolution, as traits
// see; assign names the reason.

#include <metl/fixed_function.hpp>

struct big {
  char pad[64] = {};
  int operator()() const noexcept { return pad[0]; }
};

static_assert(!metl::fixed_any_invocable<int(), 16>::fits<big>, "fits<> answers at compile time");

inline int control() {
  metl::fixed_any_invocable<int(), 128> f(big{});
  return f();
}

#ifdef METL_COMPILE_FAIL
inline void stores_an_oversized_callable() {
  metl::fixed_any_invocable<int(), 16> f;
  f.assign(big{});
}
#endif
