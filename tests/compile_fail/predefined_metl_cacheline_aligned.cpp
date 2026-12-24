// EXPECT-ERROR: METL_CACHELINE_ALIGNED must not be predefined
//
// Predefined, it changes the alignment of spsc_queue, spsc_byte_ring and
// mpmc_queue without changing METL_CACHELINE_SIZE: an ODR violation.

#ifdef METL_COMPILE_FAIL
#define METL_CACHELINE_ALIGNED alignas(4)
#endif

#include <metl/optimization.hpp>

int main() {
  return 0;
}
