// EXPECT-ERROR: spsc_queue Capacity must be at least 2
//
// The header sets a minimum of two slots.

#include <metl/spsc_queue.hpp>

using two_slots = metl::spsc_queue<int, 2>;
static_assert(two_slots::capacity() == 2, "control instantiation");

#ifdef METL_COMPILE_FAIL
using one_slot = metl::spsc_queue<int, 1>;
static_assert(one_slot::capacity() != 0, "forces the instantiation");
#endif
