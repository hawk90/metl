// EXPECT-ERROR: put parentheses around all of it
//
// A pointer and NULL: once CHECK has taken the expression apart, NULL is a plain
// integer. The error has to say what to write instead.

#include "../metl_check.hpp"

#include <cstddef>

int main() {
  const int* p = nullptr;
#ifdef METL_COMPILE_FAIL
  CHECK(p == NULL);
#else
  CHECK((p == NULL));
#endif
  return metl_test::exit_code();
}
