// EXPECT-ERROR: METL_CRC_TABLE must be 0 or 1
//
// A word instead of the number. The preprocessor reads an unknown identifier as
// 0, so -DMETL_CRC_TABLE=ON selected the table-free loop without a diagnostic.

#ifdef METL_COMPILE_FAIL
#define METL_CRC_TABLE ON
#else
#define METL_CRC_TABLE 1
#endif

#include <metl/config.hpp>

int main() {
  return 0;
}
