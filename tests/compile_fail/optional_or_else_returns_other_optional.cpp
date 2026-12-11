// EXPECT-ERROR: optional::or_else(F): F must return this same optional type
//
// std::optional mandates the same type. Another optional would be converted
// into this one, and on an empty optional<optional<int>> an empty
// optional<int> from the fallback became an ENGAGED outer optional holding it
// (#749).

#include <metl/optional.hpp>

metl::optional<metl::optional<int>> control(metl::optional<metl::optional<int>> value) {
  return value.or_else([] { return metl::optional<metl::optional<int>>(metl::optional<int>{}); });
}

#ifdef METL_COMPILE_FAIL
auto offender(metl::optional<metl::optional<int>> value) {
  return value.or_else([] { return metl::optional<int>{}; });
}
#endif
