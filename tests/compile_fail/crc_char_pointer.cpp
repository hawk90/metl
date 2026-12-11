// EXPECT-ERROR: metl::crc8/crc16/crc32 do not take a char pointer
//
// A NUL scan reads past an unterminated buffer (#167). A char array is still
// taken, scanned up to its first NUL and never past its end. The length is
// the caller's to give for a pointer.

#include <cstdint>

#include <metl/crc32.hpp>

std::uint32_t control(const char* text) {
  return metl::crc32(text, 9);
}

#ifdef METL_COMPILE_FAIL
std::uint32_t offender(const char* text) {
  return metl::crc32(text);
}
#endif
