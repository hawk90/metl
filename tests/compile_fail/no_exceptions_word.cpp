// EXPECT-ERROR: METL_NO_EXCEPTIONS must be 0 or 1
//
// A word instead of the number. The preprocessor reads an unknown identifier as
// 0, so -DMETL_NO_EXCEPTIONS=ON would leave the setting off without a diagnostic (#835).

#ifdef METL_COMPILE_FAIL
#define METL_NO_EXCEPTIONS ON
#endif

#include <metl/config.hpp>

int main() {
  return 0;
}
