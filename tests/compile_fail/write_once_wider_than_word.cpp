// EXPECT-ERROR: write_once accesses at most a machine word
//
// The type wider than a word: on a 64-bit host std::uintptr_t is 8 bytes, so
// the case needs 16, an enum over unsigned __int128. An enum is scalar to every
// standard library, where __int128 itself is not: libstdc++ under a strict
// -std=c++17 does not count it as an integer, and the scalar assertion fires
// instead. On a 32-bit core the same assertion refuses std::uint64_t and double.

#include <cstdint>

#include <metl/register_access.hpp>

__extension__ typedef unsigned __int128 u128;
enum class wide_word : u128 {};

void control(volatile std::uintptr_t* reg) {
  metl::write_once(reg, std::uintptr_t{1});
}

#ifdef METL_COMPILE_FAIL
void offender(volatile wide_word* reg) {
  metl::write_once(reg, wide_word{1});
}
#endif
