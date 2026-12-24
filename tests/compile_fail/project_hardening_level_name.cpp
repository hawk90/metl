// EXPECT-ERROR: METL_PROJECT_HARDENING must be 0 (NONE), 1 (FAST), or 2 (DEBUG)
//
// A level's name where its number belongs. The preprocessor reads an unknown
// identifier as 0, so against a METL_HARDENING of 0 it would compare equal.

#define METL_HARDENING 0
#ifdef METL_COMPILE_FAIL
#define METL_PROJECT_HARDENING DEBUG
#else
#define METL_PROJECT_HARDENING 0
#endif

#include <metl/config.hpp>

int main() {
  return 0;
}
