// EXPECT-ERROR: optional<T>: T must not be in_place_t or nullopt_t
//
// std::optional mandates this. A transform whose function returns nullopt
// built an optional<nullopt_t> from it, which is EMPTY although the source was
// engaged and the function ran (#749).

#include <metl/optional.hpp>

metl::optional<int> control(metl::optional<int> value) {
  return value.transform([](int v) { return v + 1; });
}

#ifdef METL_COMPILE_FAIL
auto offender(metl::optional<int> value) {
  return value.transform([](int) { return metl::nullopt; });
}
#endif
