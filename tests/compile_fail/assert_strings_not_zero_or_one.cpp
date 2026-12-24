// EXPECT-ERROR: METL_ASSERT_STRINGS must be 0 or 1
//
// A word instead of the number. The preprocessor reads an unknown identifier as
// 0, so -DMETL_ASSERT_STRINGS=ON dropped the text of every check without a diagnostic.

#ifdef METL_COMPILE_FAIL
#define METL_ASSERT_STRINGS ON
#else
#define METL_ASSERT_STRINGS 1
#endif

#include <metl/config.hpp>

int main() {
  return 0;
}
