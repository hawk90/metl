// EXPECT-ERROR: mpmc_queue Capacity must be at least 2
//
// With one slot, a pushed slot's sequence (pos + 1) equals a freed slot's
// (pos + Capacity): a second push would overwrite the unread element.

#include <metl/mpmc_queue.hpp>

using two_slots = metl::mpmc_queue<int, 2>;
static_assert(sizeof(two_slots) > 0, "control instantiation");

#ifdef METL_COMPILE_FAIL
using one_slot = metl::mpmc_queue<int, 1>;
static_assert(sizeof(one_slot) > 0, "forces the instantiation");
#endif
