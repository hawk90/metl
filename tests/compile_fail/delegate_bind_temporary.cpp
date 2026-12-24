// EXPECT-ERROR: delegate::bind cannot take a temporary
//
// A `const T&` parameter would bind a temporary and leave the delegate calling
// a destroyed object. The rvalue overload refuses it.

#include <metl/delegate.hpp>

struct sensor {
  int value = 3;
  int read() const { return value; }
};

inline int control() {
  const sensor s;
  auto d = metl::delegate<int()>::bind<sensor, &sensor::read>(s);
  return d();
}

#ifdef METL_COMPILE_FAIL
inline int binds_a_temporary() {
  auto d = metl::delegate<int()>::bind<sensor, &sensor::read>(sensor{});
  return d();
}
#endif
