// EXPECT-ERROR: a METL container or vocabulary type holds objects
//
// A reference: optional<T&> is not supported (a pointer is).

#include <cstdint>

#include <metl/optional.hpp>

using control = metl::optional<int>;
static_assert(sizeof(control) > 0, "control instantiation");

#ifdef METL_COMPILE_FAIL
using offender = metl::optional<int&>;
static_assert(sizeof(offender) > 0, "forces the instantiation");
#endif
