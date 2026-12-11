// EXPECT-WARNING: nodiscard
//
// expected is METL_NODISCARD as a class (#561): a call that drops the result
// drops the error with it, and for expected<void, E> the error is all there is.

#include <metl/expected.hpp>

metl::expected<void, int> write_register(int value);

int control(int value) {
  return write_register(value) ? 0 : 1;
}

#ifdef METL_COMPILE_FAIL
void offender(int value) {
  write_register(value);
}
#endif
