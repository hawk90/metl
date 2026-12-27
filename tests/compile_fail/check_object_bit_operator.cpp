// EXPECT-ERROR: put parentheses around all of it
//
// An object made by the operator would be gone before CHECK looks at it, so only
// numbers are accepted here.

#include "../metl_check.hpp"

#include <bitset>

int main() {
  const std::bitset<4> a(5);
#ifdef METL_COMPILE_FAIL
  CHECK(a & a);
#else
  CHECK((a & a) == a);
#endif
  return metl_test::exit_code();
}
