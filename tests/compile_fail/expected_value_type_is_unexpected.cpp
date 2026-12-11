// EXPECT-ERROR: expected<T, E>: T must not be in_place_t, unexpect_t or an unexpected<G>
//
// std::expected mandates this. With T an unexpected<G>, a constructor argument
// could be the value or the error: `expected<unexpected<int>, int> e = u;`
// held the value before the converting constructor from U (#561), and would
// silently hold the error after it.

#include <metl/expected.hpp>

metl::expected<int, int> control() {
  return metl::unexpected<int>(1);
}

#ifdef METL_COMPILE_FAIL
metl::expected<metl::unexpected<int>, int> offender() {
  return metl::unexpected<int>(1);
}
#endif
