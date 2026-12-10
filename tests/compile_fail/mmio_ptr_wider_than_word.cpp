// EXPECT-ERROR: mmio_ptr accesses at most a machine word
//
// The type wider than a word: on a 64-bit host std::uintptr_t is 8 bytes, so
// the case needs 16. __int128 is scalar under GCC and Clang. On a 32-bit core
// the same assertion refuses std::uint64_t and double (#167).

#include <cstdint>

#include <metl/mmio.hpp>

__extension__ typedef unsigned __int128 wide_word;

std::uintptr_t control(std::uintptr_t address) {
  return metl::mmio_ptr<std::uintptr_t>(address).read();
}

#ifdef METL_COMPILE_FAIL
wide_word offender(std::uintptr_t address) {
  return metl::mmio_ptr<wide_word>(address).read();
}
#endif
