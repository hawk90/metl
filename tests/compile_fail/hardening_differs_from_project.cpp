// EXPECT-ERROR: METL_HARDENING differs from
//
// The build system set one level for the project, and this file asks for
// another. Two -D of METL_HARDENING would be settled by their order on the
// command line, and a function that only returns a METL type would link (#679).

#define METL_PROJECT_HARDENING 1

#ifdef METL_COMPILE_FAIL
#define METL_HARDENING 0
#else
#define METL_HARDENING METL_HARDENING_FAST
#endif

#include <metl/config.hpp>

int main() {
  return 0;
}
