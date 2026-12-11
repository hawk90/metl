// EXPECT-ERROR: optional<T>: T must not be in_place_t or nullopt_t
//
// std::optional mandates this. optional<in_place_t>(in_place) is engaged
// through the in-place constructor, so a transform whose function returns
// in_place could not say whether it meant a value (#749).

#include <metl/in_place.hpp>
#include <metl/optional.hpp>

metl::optional<int> control() {
  return metl::optional<int>(metl::in_place, 1);
}

#ifdef METL_COMPILE_FAIL
metl::optional<const metl::in_place_t> offender() {
  return metl::optional<const metl::in_place_t>(metl::in_place);
}
#endif
