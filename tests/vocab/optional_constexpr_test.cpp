// Proves metl::optional is GENUINELY constexpr on a C++20 toolchain (its
// storage lifetime runs through metl::detail::construct_at / destroy_at, which
// are constant-evaluable in C++20) and is a harmless no-op on C++17, where the
// placement-new fallback is — correctly — not constant-evaluable.
//
// The static_asserts below are compiled only where that path is actually active;
// elsewhere the file still builds and its runtime smoke still runs, so the test
// is green in every configuration in the matrix.
//
// That also means it is green when it verified nothing, so it prints which.

#include "metl_check.hpp"

#include <cstdio>

#include <metl/detail/construct.hpp>
#include <metl/optional.hpp>

// After the METL headers on purpose: included first, <version> would define the
// feature-test macro for construct.hpp and hide exactly the bug below. <utility>
// may include it.
#include <utility>
#include <version>

// Gate on what the library gates on (detail/construct.hpp), not __cplusplus:
// C++20 mode with a standard library that has no constexpr construct_at cannot
// build a value in a constant expression. When the library does have it, the
// path must be on. It once was off under libstdc++, because construct.hpp
// tested the macro before including the header that defines it.
#if defined(__cpp_lib_constexpr_dynamic_alloc) && __cpp_lib_constexpr_dynamic_alloc >= 201907L && \
    defined(__cpp_constexpr) && __cpp_constexpr >= 201907L
static_assert(METL_DETAIL_CONSTEXPR_LIFETIME == 1,
              "the standard library provides constexpr construct_at, but METL's C++20 constexpr path is off");
#endif

#if METL_DETAIL_CONSTEXPR_LIFETIME

// A value constructed and observed entirely within constant evaluation.
constexpr int constexpr_roundtrip() {
  const metl::optional<int> some{42};
  const metl::optional<int> none{};
  const int a = some.has_value() ? some.value() : -1;
  const int b = none.has_value() ? 100 : 0;
  return a + b;  // 42
}
static_assert(constexpr_roundtrip() == 42, "optional must be constant-evaluable in C++20");

constexpr metl::optional<int> kGlobal{7};
static_assert(kGlobal.has_value(), "constexpr optional variable must hold a value");
static_assert(*kGlobal == 7, "constexpr optional operator* must be usable in constant evaluation");
static_assert(*std::move(kGlobal) == 7, "and so must the const rvalue overload (#842)");

// in_place construction is likewise constant-evaluable.
constexpr metl::optional<int> kInPlace{metl::in_place, 9};
static_assert(kInPlace.value() == 9, "constexpr in_place optional");

#endif  // METL_DETAIL_CONSTEXPR_LIFETIME

int main() {
#if METL_DETAIL_CONSTEXPR_LIFETIME
  std::printf("optional_constexpr_test: constexpr-lifetime path ACTIVE (asserts compiled)\n");
#else
  std::printf("optional_constexpr_test: constexpr-lifetime path inactive; runtime smoke only\n");
#endif

  metl::optional<int> o{5};
  CHECK(o.has_value());
  CHECK_EQ(*o, 5);
  o.reset();
  CHECK(!o.has_value());
  metl::optional<int> e{metl::in_place, 11};
  CHECK_EQ(e.value(), 11);
  return metl_test::exit_code();
}
