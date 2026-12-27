#pragma once

// Tiny, dependency-free test-assertion helper for METL's exit-code-based tests.
//
// Historically a failing test only signalled via a numeric return code, so a
// red test never said *which* line or value was wrong. CHECK prints
//
//   <file>:<line>: CHECK failed: <expr>
//   <file>:<line>: CHECK failed: <a> < <b> (left = <va>, right = <vb>)
//
// to stderr, records the failure, and lets the test keep running. Return
// metl_test::exit_code() (0 on success, 1 if any check failed) from main().
//
// Usage:
//   #include "metl_check.hpp"
//   int main() {
//     CHECK(v.empty());
//     CHECK(v.size() < v.capacity());  // prints both sizes when it fails
//     return metl_test::exit_code();
//   }

#include <cstddef>
#include <cstdio>
#include <type_traits>
#include <utility>

#include <metl/config.hpp>

namespace metl_test {

// METL_ASSERT compiles to nothing at METL_HARDENING_NONE, so a check that
// expects one to fire means something only where it is active. METL_HARDEN is
// never stripped and needs no gate.
inline constexpr bool asserts_active = METL_HARDENING >= METL_HARDENING_FAST;

// What a test returns when this build gives it nothing to check (no ASan, no
// exceptions, no interrupt masking). CTest reports it as skipped through
// SKIP_RETURN_CODE, and tools/target/run_qemu_tests.py does the same, so a test that
// cannot run is never counted as a pass.
inline constexpr int skip_code = 77;

inline int skip(const char* test, const char* reason) {
  std::printf("%s: skipped (%s)\n", test, reason);
  return skip_code;
}

inline int& failure_count() {
  static int count = 0;
  return count;
}

// Where failures are printed; null is stderr. Only the test of this file sets it.
inline std::FILE* report_file = nullptr;

inline std::FILE* report_to() {
  return report_file != nullptr ? report_file : stderr;
}

template <typename T>
inline void print_value(std::FILE* out, const T& value) {
  if constexpr (std::is_same<T, bool>::value) {
    std::fprintf(out, "%s", value ? "true" : "false");
  } else if constexpr (std::is_same<T, char>::value) {
    if (value >= ' ' && value <= '~') {
      std::fprintf(out, "'%c'", value);
    } else {  // a raw '\0' would cut the log
      std::fprintf(out, "'\\x%02x'", static_cast<unsigned>(static_cast<unsigned char>(value)));
    }
  } else if constexpr (std::is_enum<T>::value) {
    // As a number, also where the underlying type is char or bool.
    print_value(out, +static_cast<std::underlying_type_t<T>>(value));
  } else if constexpr (std::is_integral<T>::value && std::is_signed<T>::value) {
    std::fprintf(out, "%lld", static_cast<long long>(value));
  } else if constexpr (std::is_integral<T>::value) {
    std::fprintf(out, "%llu", static_cast<unsigned long long>(value));
  } else if constexpr (std::is_floating_point<T>::value) {
    std::fprintf(out, "%g", static_cast<double>(value));
  } else if constexpr (std::is_array<T>::value && std::is_same<std::remove_extent_t<T>, char>::value) {
    // A literal, or a buffer that may lack its terminator.
    std::fprintf(out, "\"%.*s\"", static_cast<int>(std::extent<T>::value), value);
  } else if constexpr (std::is_same<T, std::nullptr_t>::value) {
    std::fprintf(out, "nullptr");
  } else if constexpr (std::is_pointer<T>::value && !std::is_function<std::remove_pointer_t<T>>::value) {
    // The address, also of a char*: that is what was compared, and the pointer
    // may be null or point at bytes with no terminator.
    std::fprintf(out, "%p", const_cast<const void*>(static_cast<const volatile void*>(value)));
  } else {
    std::fprintf(out, "<unprintable>");
  }
}

// Returns the condition so a check can also gate the code after it:
//
//   if (CHECK(p != nullptr)) { CHECK(p->value == 20); }
//
// Checks are deliberately non-fatal — they record and let the test run on —
// so a plain CHECK(p != nullptr) does not stop the next line from
// dereferencing p. Where the follow-up would be undefined behaviour rather
// than another failure line, guard it with the returned value.
inline bool check(bool condition, const char* expr, const char* file, int line) {
  if (!condition) {
    std::fprintf(report_to(), "%s:%d: CHECK failed: %s\n", file, line, expr);
    ++failure_count();
  }
  return condition;
}

// How a check keeps a side until it has printed it. A number is copied, so that
// a volatile one is read once and the value printed is the value compared, and
// so that a bit-field and a static const member without a definition, which no
// reference can name, work. Anything else is a reference into the expression,
// not a const one: a type may compare differently when it is const.
// The copy of an unsigned bit-field is unsigned, where the bit-field itself would
// be promoted to int; -Wsign-compare reports each comparison that this changes.
template <typename T>
inline constexpr bool is_number = std::is_arithmetic<T>::value || std::is_enum<T>::value;

template <typename T>
using held = std::conditional_t<is_number<std::remove_cv_t<T>>, std::remove_cv_t<T>, T&>;

template <typename A, typename B>
inline void print_sides(const A& lhs, const B& rhs) {
  std::fprintf(report_to(), " (left = ");
  print_value(report_to(), lhs);
  std::fprintf(report_to(), ", right = ");
  print_value(report_to(), rhs);
  std::fprintf(report_to(), ")\n");
}

// How CHECK(a < b) knows both values: the macro puts `splitter{} OP` in front of
// the expression, where OP binds before == and != and, from the left, no later
// than <. So `splitter{} OP a` is a left_side, and `left_side < b` a comparison
// that has the result and both sides. In `a < b && c` the && takes the
// comparison as a bool: it still stops early, and no values are printed.
//
// An expression that cannot be split does not compile, and the error says to put
// parentheses around all of it: CHECK((a <=> b) < 0) becomes
// CHECK(((a <=> b) < 0)). That works for any expression, and prints no values.
// A comma in braces needs it too, CHECK((v == T{1, 2})), since a macro splits its
// arguments there. CHECK is not variadic to avoid that: CHECK(x, 5) would then
// check 5.
//
// A and B are `held` types. A reference among them is into the full expression
// that CHECK is in, so a temporary lives as long as it does.
template <typename A, typename B>
struct comparison {
  A lhs;
  B rhs;
  bool passed;
  explicit operator bool() const { return passed; }
};

template <typename A>
struct left_side {
  A value;
  explicit operator bool() const { return static_cast<bool>(value); }
};

struct splitter {};

// Clang warns about << in front of a comparison (-Woverloaded-shift-op-
// parentheses), GCC about <= there (-Wparentheses).
#if defined(__clang__)
#define METL_TEST_SPLIT <=
#else
#define METL_TEST_SPLIT <<
#endif

// Each operator has one overload for a number, by value, and one for the rest.
// The forwarding reference makes that one an exact match: with `const A&` it
// ties with the comparison templates of the types under test, such as
// metl::optional's.
template <typename T, bool Number>
using when_number = std::enable_if_t<is_number<std::remove_cv_t<std::remove_reference_t<T>>> == Number, int>;

template <typename A, when_number<A, true> = 0>
left_side<A> operator METL_TEST_SPLIT(splitter&&, A value) {
  return {value};
}
template <typename A, when_number<A, false> = 0>
left_side<held<std::remove_reference_t<A>>> operator METL_TEST_SPLIT(splitter&&, A&& value) {
  return {value};
}

#define METL_TEST_CANNOT_SPLIT_MESSAGE                                                   \
  "CHECK cannot split this expression: put parentheses around all of it, CHECK((...)), " \
  "or compare a pointer with nullptr"

// These bind no earlier than the operator that splits, so in `flags & mask` the
// left_side meets them first. Their result is the new left side. Only for
// numbers: an object made here would be gone before CHECK looks at it.
#define METL_TEST_ARITHMETIC(OP)                                                                     \
  template <typename A, typename B, typename R = decltype(std::declval<A&>() OP std::declval<B&>())> \
  left_side<R> operator OP(left_side<A>&& lhs, B rhs) {                                              \
    static_assert(is_number<B> && is_number<R>, METL_TEST_CANNOT_SPLIT_MESSAGE);                     \
    return {lhs.value OP rhs};                                                                       \
  }

#define METL_TEST_COMPARISON(OP, CAN)                                                                    \
  template <typename A, typename B, typename = void>                                                     \
  struct CAN : std::false_type {};                                                                       \
  template <typename A, typename B>                                                                      \
  struct CAN<A, B, std::void_t<decltype(std::declval<A&>() OP std::declval<B&>())>> : std::true_type {}; \
  template <typename A, typename B, when_number<B, true> = 0>                                            \
  comparison<A, B> operator OP(left_side<A>&& lhs, B rhs) {                                              \
    static_assert(CAN<A, B>::value, METL_TEST_CANNOT_SPLIT_MESSAGE);                                     \
    return {lhs.value, rhs, static_cast<bool>(lhs.value OP rhs)};                                        \
  }                                                                                                      \
  template <typename A, typename B, when_number<B, false> = 0>                                           \
  comparison<A, held<std::remove_reference_t<B>>> operator OP(left_side<A>&& lhs, B&& rhs) {             \
    static_assert(CAN<A, B>::value, METL_TEST_CANNOT_SPLIT_MESSAGE);                                     \
    return {lhs.value, rhs, static_cast<bool>(lhs.value OP rhs)};                                        \
  }
METL_TEST_ARITHMETIC(&)
METL_TEST_ARITHMETIC(|)
METL_TEST_ARITHMETIC(^)
#if !defined(__clang__)  // where that operator is << itself
METL_TEST_ARITHMETIC(<<)
METL_TEST_ARITHMETIC(>>)
#endif
#undef METL_TEST_ARITHMETIC
METL_TEST_COMPARISON(==, can_equal)
METL_TEST_COMPARISON(!=, can_differ)
METL_TEST_COMPARISON(<, can_be_less)
METL_TEST_COMPARISON(<=, can_be_less_equal)
METL_TEST_COMPARISON(>, can_be_greater)
METL_TEST_COMPARISON(>=, can_be_greater_equal)
#undef METL_TEST_COMPARISON

template <typename T>
inline bool check_split(const T& result, const char* expr, const char* file, int line) {
  return check(static_cast<bool>(result), expr, file, line);
}

template <typename A, typename B>
inline bool check_split(const comparison<A, B>& result, const char* expr, const char* file, int line) {
  if (!result.passed) {
    std::fprintf(report_to(), "%s:%d: CHECK failed: %s", file, line, expr);
    print_sides(result.lhs, result.rhs);
    ++failure_count();
  }
  return result.passed;
}

// For the pointer-returning lookups (handle_pool::get, static_unordered_map::
// find, ...) that report "absent" as nullptr. CHECK(*pool.get(h) == 0)
// asserts two things and checks one: on a miss the dereference is undefined
// behaviour, so the test crashes instead of reporting. Checking the pointer
// first turns a miss into an ordinary failure line.
template <typename T, typename B>
inline void check_deref_eq(
    const T* ptr, const B& rhs, const char* ptr_expr, const char* expr, const char* file, int line) {
  if (ptr == nullptr) {
    std::fprintf(report_to(), "%s:%d: CHECK_DEREF_EQ failed: %s is null\n", file, line, ptr_expr);
    ++failure_count();
    return;
  }
  check_split(splitter {} METL_TEST_SPLIT(*ptr) == (rhs), expr, file, line);
}

inline int exit_code() {
  const int failures = failure_count();
  if (failures > 0) {
    std::fprintf(stderr, "FAILED: %d check(s) failed\n", failures);
    return 1;
  }
  return 0;
}

}  // namespace metl_test

// static_cast<bool> so types with an explicit operator bool (e.g. optional,
// expected, function_ref) can be checked directly.
#define CHECK(expr) \
  ::metl_test::check_split(::metl_test::splitter {} METL_TEST_SPLIT expr, #expr, __FILE__, __LINE__)

// CHECK(lhs == rhs) under its older name (#914). New tests use CHECK.
#define CHECK_EQ(lhs, rhs)  \
  ::metl_test::check_split( \
      ::metl_test::splitter {} METL_TEST_SPLIT(lhs) == (rhs), #lhs " == " #rhs, __FILE__, __LINE__)

#define CHECK_DEREF_EQ(ptr, rhs) \
  ::metl_test::check_deref_eq((ptr), (rhs), #ptr, "*" #ptr " == " #rhs, __FILE__, __LINE__)
