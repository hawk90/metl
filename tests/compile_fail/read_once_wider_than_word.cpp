// EXPECT-ERROR: read_once accesses at most a machine word
//
// The type wider than a word: on a 64-bit host std::uintptr_t is 8 bytes, so
// the case needs 16. __int128 is scalar under GCC and Clang. On a 32-bit core
// the same assertion refuses std::uint64_t and double (#167).

#include <cstdint>

#include <metl/register_access.hpp>

__extension__ typedef unsigned __int128 wide_word;

std::uintptr_t control(const volatile std::uintptr_t* reg) {
  return metl::read_once(reg);
}

#ifdef METL_COMPILE_FAIL
wide_word offender(const volatile wide_word* reg) {
  return metl::read_once(reg);
}
#endif
