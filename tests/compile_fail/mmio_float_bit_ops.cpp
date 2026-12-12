// EXPECT-ERROR: mmio bit operations need an integer or enum T
//
// A float register reads and writes, but has no bits to mask: the bit helpers
// refuse it by name instead of failing on `|` or `~` inside the header (#754).
// A signed integer register keeps its bit operations.

#include <cstdint>

#include <metl/mmio.hpp>

void control(volatile float* reg, volatile std::int32_t* sreg) {
  const metl::mmio_ptr<float> p(reg);
  p.write(p.read() + 1.0F);  // read/write of a float register still compiles
  const metl::mmio_ptr<std::int32_t> s(sreg);
  s.set_bits(4);  // a signed register keeps its bit operations
  s.clear_bits(1);
}

#ifdef METL_COMPILE_FAIL
void offender(volatile float* reg) {
  const metl::mmio_ptr<float> p(reg);
  p.set_bits(1.0F);
}
#endif
