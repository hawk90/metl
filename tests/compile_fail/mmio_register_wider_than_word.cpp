// EXPECT-ERROR: mmio_register accesses at most a machine word
//
// The type wider than a word: on a 64-bit host std::uintptr_t is 8 bytes, so
// the case needs 16, an enum over unsigned __int128. An enum is scalar to every
// standard library, where __int128 itself is not: libstdc++ under a strict
// -std=c++17 does not count it as an integer, and the scalar assertion fires
// instead. On a 32-bit core the same assertion refuses std::uint64_t and double.

#include <cstdint>

#include <metl/mmio.hpp>

__extension__ typedef unsigned __int128 u128;
enum class wide_word : u128 {};

std::uintptr_t control() {
  return metl::mmio_register<std::uintptr_t, 0x40000000u>::read();
}

#ifdef METL_COMPILE_FAIL
wide_word offender() {
  return metl::mmio_register<wide_word, 0x40000000u>::read();
}
#endif
