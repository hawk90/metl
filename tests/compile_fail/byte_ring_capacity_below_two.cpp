// EXPECT-ERROR: spsc_byte_ring Capacity must be at least 2
//
// The header sets a minimum of two bytes.

#include <metl/spsc_byte_ring.hpp>

using two_bytes = metl::spsc_byte_ring<2>;
static_assert(sizeof(two_bytes) > 0, "control instantiation");

#ifdef METL_COMPILE_FAIL
using one_byte = metl::spsc_byte_ring<1>;
static_assert(sizeof(one_byte) > 0, "forces the instantiation");
#endif
