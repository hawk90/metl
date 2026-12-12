// EXPECT-ERROR: mmio bit operations need an integer or enum T
//
// A pointer register (a DMA source address, say) reads and writes, but has no
// bits to mask: the bit helpers refuse it by name instead of failing on `|` or
// `~` inside the header (#754).

#include <cstdint>

#include <metl/mmio.hpp>

void control(const std::uint8_t* volatile* reg, const std::uint8_t* buffer) {
  const metl::mmio_ptr<const std::uint8_t*> p(reg);
  p.write(buffer);  // read/write of a pointer register still compiles
  (void)p.read();
}

#ifdef METL_COMPILE_FAIL
void offender(const std::uint8_t* volatile* reg, const std::uint8_t* buffer) {
  const metl::mmio_ptr<const std::uint8_t*> p(reg);
  p.clear_bits(buffer);
}
#endif
