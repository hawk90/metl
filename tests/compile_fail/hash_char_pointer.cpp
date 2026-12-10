// EXPECT-ERROR: fnv1a_hash does not hash a char pointer
//
// A pointer has no bound, so its NUL scan reads past an unterminated buffer
// (#167). A span, a fixed_string or a char array carries one.

#include <cstddef>

#include <metl/hash.hpp>
#include <metl/span.hpp>

std::size_t control(const char* text) {
  return metl::fnv1a_hash{}(metl::span<const char>(text, 3));
}

#ifdef METL_COMPILE_FAIL
std::size_t offender(const char* text) {
  return metl::fnv1a_hash{}(text);
}
#endif
