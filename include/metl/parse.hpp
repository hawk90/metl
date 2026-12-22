#pragma once

/// @file
/// @brief Progress guarantees for the bounded parsers (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | every function in this header | wait-free, bounded by the input span |
///
/// A parse reads at most one character per iteration and stops at the first
/// character that cannot extend the number, so the worst case is the length of
/// the span you pass -- and a 64-bit value runs out of digits long before a
/// realistic buffer runs out of characters.
///
/// The input is a `metl::span<const char>` and never a `const char*`, which is
/// the one design decision in this header worth stating as a guarantee. The
/// `const char*` overloads on `metl::hash`, `metl::fixed_string` and the CRC
/// headers are bounded only by the caller's NUL terminator; METL cannot bound
/// them, and a buffer without a terminator reads past its end. Text coming off a
/// wire is exactly the input that has no terminator, so the parsers refuse to
/// take one.

// Bounded text-to-integer conversion: the mirror of metl/format.hpp.
//
// The gap this fills is the same one, read backwards. `metl/format.hpp` turns a
// number into characters for a log line or a protocol field; nothing in
// `include/metl` turned characters back into a number, so a caller receiving
// `TEMP=21` over a UART had `<cstdlib>`'s `strtol` (locale-aware, sets `errno`,
// and takes a NUL-terminated string it will happily run off the end of),
// `<charconv>` (which METL does not include and will not start including), or a
// hand-rolled loop in every project. `examples/uart_byte_ring.cpp` already
// assembles such a line and had no way to read the number out of it.
//
// DELIBERATELY NOT A SCANF. There is no format string here, no `%d`, and no
// whitespace skipping. A protocol field with a space in front of it is a
// different field, and silently accepting one is the kind of surprise
// docs/SCOPE.md forbids. What is here is the small set embedded parsing needs:
// unsigned decimal, signed decimal, and hex.
//
// FLOATING POINT IS NOT HERE, and is not an oversight. `metl/format.hpp` does
// not format floats either -- correctly-rounded conversion is a table and a lot
// of code in every image that links it, and most MCU firmware that reads `21.5`
// off a wire wants fixed-point anyway. Parse the integer part and the fraction
// digits separately and scale; `examples/wire_values.cpp` shows the four lines
// that takes.
//
// Composes with the rest of the library through spans it already produces:
//
//     const auto bytes = ring.readable_span();         // spsc_byte_ring: span<const std::byte>
//     const metl::span<const char> line(reinterpret_cast<const char*>(bytes.data()), bytes.size());
//     const auto parsed = metl::try_parse_uint<std::uint16_t>(line);
//
// CONSTANT-EVALUABLE SINCE C++20; IN C++17 ONLY THE VERDICT. These return a
// `metl::expected`, so a table of text can be parsed at build time from C++20,
// and a bad entry fails the build. In C++17 a call is a constant expression
// too, and `has_value()` on its result is, so a bad entry can still fail the
// build; but the parsed value cannot be read in one (`expected`'s `operator*`
// and `value()` are constexpr from C++20), so a table's values are parsed at
// startup. That is the one place parse.hpp does not mirror format.hpp, whose
// `span` results are readable at compile time in every standard. The arithmetic core in
// `detail` is constant-evaluable in C++17 too, and is tested that way.

#include "metl/assert.hpp"
#include "metl/config.hpp"
#include "metl/detail/plain_integer.hpp"
#include "metl/expected.hpp"
#include "metl/span.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Why a parse did not produce a number.
enum class parse_error : unsigned char {
  /// The span was empty. Distinguished from `not_a_number` because "nothing
  /// arrived yet" and "garbage arrived" are different things to a caller
  /// draining a stream.
  empty,
  /// The span was not empty but does not start with a number: no digit, or a
  /// `-` with no digit after it.
  not_a_number,
  /// The digits are a number, but not one `T` can hold.
  out_of_range,
};

/// @brief A parsed value and the characters that followed it.
///
/// @tparam T The integer type that was parsed.
///
/// `tail` is what scanning a stream needs: after reading `21` out of `21.5`,
/// `tail` is `.5`. To require that the whole span was a number and nothing else,
/// check `tail.empty()` -- that is one line at the call site and avoids a second
/// set of `_exact` overloads.
template <typename T>
struct parsed {
  T value;                ///< The number.
  span<const char> tail;  ///< Everything after the last character consumed.
};

namespace detail {

METL_NODISCARD constexpr bool is_decimal_digit(char character) noexcept {
  return character >= '0' && character <= '9';
}

/// Hex digit value, or 16 for "not a hex digit". Both letter cases are accepted,
/// because `metl::format_hex` can emit either and a parser that rejected the
/// output of its own mirror would be indefensible.
constexpr unsigned hex_digit_value(char character) noexcept {
  if (character >= '0' && character <= '9') {
    return static_cast<unsigned>(character - '0');
  }
  if (character >= 'a' && character <= 'f') {
    return static_cast<unsigned>(character - 'a') + 10u;
  }
  if (character >= 'A' && character <= 'F') {
    return static_cast<unsigned>(character - 'A') + 10u;
  }
  return 16u;
}

/// The type the digits are accumulated in: `T`'s own unsigned counterpart, but
/// never narrower than `unsigned`.
///
/// This is a code-size decision, measured rather than assumed. Folding every
/// width in `unsigned long long` measures **1504 bytes** in a Cortex-M0 image
/// against 812 on a Cortex-M3 -- ARMv6-M has no divide instruction and no 64-bit
/// arithmetic, so a `uint16_t` field would be parsed with 64-bit helper calls
/// it never needs. Accumulating in `T`'s width keeps a 16-bit field 32-bit and
/// leaves the 64-bit path for the callers that actually asked for 64 bits.
template <typename T>
using parse_accumulator_t =
    std::conditional_t<(sizeof(T) > sizeof(unsigned)), std::make_unsigned_t<T>, unsigned>;

/// Outcome of folding a run of digits.
template <typename Acc>
struct digit_run {
  Acc value;
  std::size_t consumed;
  bool overflowed;
};

/// Fold decimal digits from the front of @p text, stopping at the first
/// non-digit, and report whether the run exceeded the limit.
///
/// The limit arrives **pre-divided**, as @p limit_head (`limit / 10`) and
/// @p limit_tail (`limit % 10`), for the same measured reason as
/// `parse_accumulator_t`: every caller's limit is a compile-time constant, but
/// dividing it inside this function leaves the division in the image on a target
/// with no divider. Callers pass the constants of `parse_limits`
/// (`try_parse_int` selects between the positive and the negative pair at run
/// time), so the divide happens in the compiler.
///
/// The test is `value > limit_head || (value == limit_head && digit >
/// limit_tail)` rather than the tempting `value * 10 + digit > limit`, which
/// cannot work: the product it needs to compare has already wrapped by the time
/// the comparison runs. Digits keep being consumed after an overflow, so
/// `consumed` covers the whole number, and a caller can go on after it.
template <typename Acc>
constexpr digit_run<Acc> fold_decimal(span<const char> text, Acc limit_head, Acc limit_tail) noexcept {
  Acc value = 0;
  std::size_t index = 0;
  bool overflowed = false;

  while (index < text.size() && is_decimal_digit(text[index])) {
    const auto digit = static_cast<Acc>(text[index] - '0');
    if (value > limit_head || (value == limit_head && digit > limit_tail)) {
      overflowed = true;
    } else {
      value = static_cast<Acc>(value * Acc{10} + digit);
    }
    ++index;
  }
  return digit_run<Acc>{value, index, overflowed};
}

/// Fold hex digits from the front of @p text. Same shape and the same
/// pre-divided limit as `fold_decimal`, without the tail: the limit of every
/// unsigned type ends in the hex digit F, so a value equal to @p limit_head
/// (`limit / 16`) takes any digit.
template <typename Acc>
constexpr digit_run<Acc> fold_hex(span<const char> text, Acc limit_head) noexcept {
  Acc value = 0;
  std::size_t index = 0;
  bool overflowed = false;

  while (index < text.size() && hex_digit_value(text[index]) < 16u) {
    const auto digit = static_cast<Acc>(hex_digit_value(text[index]));
    if (value > limit_head) {
      overflowed = true;
    } else {
      value = static_cast<Acc>(value * Acc{16} + digit);
    }
    ++index;
  }
  return digit_run<Acc>{value, index, overflowed};
}

/// The largest magnitude a negative `T` can represent, computed without ever
/// negating the minimum -- `-std::numeric_limits<T>::min()` is undefined, which
/// is the same hazard `metl/format.hpp`'s `magnitude_of` exists to avoid.
///
/// `parse_accumulator_t<T>` is never narrower than `T`'s unsigned counterpart,
/// so `max() + 1` cannot wrap here.
template <typename T>
constexpr parse_accumulator_t<T> negative_limit_of() noexcept {
  using accumulator_t = parse_accumulator_t<T>;
  return static_cast<accumulator_t>(static_cast<accumulator_t>(std::numeric_limits<T>::max()) + 1);
}

/// What `fold_decimal` and `fold_hex` compare against for `T`, pre-divided. All
/// `constexpr`, so the divide happens in the compiler and not in an ARMv6-M
/// image that has no divide instruction. Constants, not a function around the
/// fold: that changed what GCC inlines, and the probe image grew by 36 to 80
/// bytes on Cortex-M0 and M4.
template <typename T>
struct parse_limits {
  using accumulator_t = parse_accumulator_t<T>;
  static constexpr auto positive = static_cast<accumulator_t>(std::numeric_limits<T>::max());
  static constexpr accumulator_t head = positive / accumulator_t{10};
  static constexpr accumulator_t tail = positive % accumulator_t{10};
  /// No hex tail: the parsers assert that `T` is unsigned there, so the limit
  /// ends in the hex digit F.
  static constexpr accumulator_t hex_head = positive / accumulator_t{16};
};

/// The larger limit of a negative number. The two differ by one and must not be
/// shared: that is what lets "-32768" parse as an int16_t.
template <typename T>
struct parse_negative_limits {
  using accumulator_t = parse_accumulator_t<T>;
  static constexpr accumulator_t limit = negative_limit_of<T>();
  static constexpr accumulator_t head = limit / accumulator_t{10};
  static constexpr accumulator_t tail = limit % accumulator_t{10};
};

/// The magnitude of an accepted number, with its sign.
template <typename T>
constexpr T signed_value(parse_accumulator_t<T> value, bool negative) noexcept {
  if (!negative) {
    return static_cast<T>(value);
  }
  // value is at most max()+1. Negating max() is fine; the extra one is the
  // minimum, which is returned directly because -min() does not exist.
  if (value == negative_limit_of<T>()) {
    return std::numeric_limits<T>::min();
  }
  return static_cast<T>(-static_cast<T>(value));
}

}  // namespace detail

// ---------------------------------------------------------------------------
// Unsigned decimal
// ---------------------------------------------------------------------------

/// @brief Read an unsigned decimal number from the front of @p text.
/// @tparam T The unsigned integer type to produce; must be named explicitly.
/// @param text Characters to read. Not modified, and not required to be
///        NUL-terminated.
/// @return The value and the characters after it, or a `parse_error`.
/// @note No sign is accepted, not even `+`. `std::from_chars` takes the same
///       position, and for an unsigned field a `-` is a protocol error the
///       caller should see rather than a value silently wrapped.
/// @note Leading whitespace is **not** skipped and leading zeros **are**
///       accepted: `007` is 7, and ` 7` is `not_a_number`.
/// @note Overflow is reported, never wrapped. `try_parse_uint<std::uint8_t>` on
///       `"256"` is `out_of_range`, not `0`.
template <typename T>
METL_NODISCARD constexpr expected<parsed<T>, parse_error> try_parse_uint(span<const char> text) noexcept {
  static_assert(detail::is_plain_integer_v<T>,
                "try_parse_uint produces an integer: bool and the character types are excluded "
                "because reading them as numbers is almost never what was meant");
  static_assert(std::is_unsigned_v<T>,
                "try_parse_uint produces an UNSIGNED value and rejects a leading '-'. Use "
                "try_parse_int for a field that may be negative");

  if (text.empty()) {
    return unexpected<parse_error>(parse_error::empty);
  }
  const auto run = detail::fold_decimal(text, detail::parse_limits<T>::head, detail::parse_limits<T>::tail);
  if (run.consumed == 0) {
    return unexpected<parse_error>(parse_error::not_a_number);
  }
  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }
  return parsed<T>{static_cast<T>(run.value), text.subspan(run.consumed)};
}

/// @brief `try_parse_uint`, and where the number ended, whatever the result.
/// @param text Characters to read.
/// @param[out] rest What is left of @p text: after the digits of a number, one
///        that is `out_of_range` included; all of @p text on `empty` and
///        `not_a_number`. May be the span passed as @p text.
/// @return As `try_parse_uint(text)`.
///
/// For a list, where one number that does not fit should not end the reading:
///
///     while (!line.empty()) {
///       const auto field = metl::try_parse_uint<std::uint16_t>(line, line);
///       if (!field && field.error() != metl::parse_error::out_of_range) {
///         break;  // not a number: `line` still starts at it
///       }
///       // ... use *field, or note the oversized one ...
///       line = line.empty() ? line : line.subspan(1);  // the separator
///     }
template <typename T>
METL_NODISCARD constexpr expected<parsed<T>, parse_error> try_parse_uint(span<const char> text,
                                                                         span<const char>& rest) noexcept {
  static_assert(detail::is_plain_integer_v<T>,
                "try_parse_uint produces an integer: bool and the character types are excluded "
                "because reading them as numbers is almost never what was meant");
  static_assert(std::is_unsigned_v<T>,
                "try_parse_uint produces an UNSIGNED value and rejects a leading '-'. Use "
                "try_parse_int for a field that may be negative");
  if (text.empty()) {
    rest = text;
    return unexpected<parse_error>(parse_error::empty);
  }
  const auto run = detail::fold_decimal(text, detail::parse_limits<T>::head, detail::parse_limits<T>::tail);
  if (run.consumed == 0) {
    rest = text;
    return unexpected<parse_error>(parse_error::not_a_number);
  }
  rest = text.subspan(run.consumed);
  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }
  return parsed<T>{static_cast<T>(run.value), text.subspan(run.consumed)};
}

/// @brief Read an unsigned decimal number from the front of @p text.
/// @tparam T The unsigned integer type to produce.
/// @param text Characters to read.
/// @return The value and the characters after it.
/// @pre @p text starts with a number that fits in `T`; anything else asserts and
///      aborts.
/// @warning **Use this only on text you produced or control** — a table of
///          compile-time constants, or something `metl::format_uint` just wrote.
///          Text off a wire is untrusted by definition, and turning a malformed
///          packet into a reset is not error handling. That case is what
///          `try_parse_uint` is for.
template <typename T>
METL_NODISCARD constexpr parsed<T> parse_uint(span<const char> text) noexcept {
  const expected<parsed<T>, parse_error> result = try_parse_uint<T>(text);
  METL_HARDEN(result.has_value());
  return result.value();
}

// ---------------------------------------------------------------------------
// Signed decimal
// ---------------------------------------------------------------------------

/// @brief Read a signed decimal number from the front of @p text.
/// @tparam T The signed integer type to produce; must be named explicitly.
/// @param text Characters to read.
/// @return The value and the characters after it, or a `parse_error`.
/// @note A leading `-` is accepted; a leading `+` is **not**, matching
///       `std::from_chars`. `"-"` alone is `not_a_number`.
/// @note The most negative value parses correctly. The magnitude is folded in
///       the unsigned domain and only then given its sign, so `"-32768"` into an
///       `std::int16_t` is `-32768` and not an overflow report.
template <typename T>
METL_NODISCARD constexpr expected<parsed<T>, parse_error> try_parse_int(span<const char> text) noexcept {
  static_assert(detail::is_plain_integer_v<T>,
                "try_parse_int produces an integer: bool and the character types are excluded "
                "because reading them as numbers is almost never what was meant");
  static_assert(std::is_signed_v<T>,
                "try_parse_int produces a SIGNED value. Use try_parse_uint for an unsigned "
                "field, so that a leading '-' is refused rather than wrapped");

  if (text.empty()) {
    return unexpected<parse_error>(parse_error::empty);
  }
  const bool negative = text[0] == '-';
  const span<const char> digits = negative ? text.subspan(std::size_t{1}) : text;

  // A runtime select between constants, rather than a runtime divide.
  using positive_t = detail::parse_limits<T>;
  using negative_t = detail::parse_negative_limits<T>;
  const auto limit_head = negative ? negative_t::head : positive_t::head;
  const auto limit_tail = negative ? negative_t::tail : positive_t::tail;
  const auto run = detail::fold_decimal(digits, limit_head, limit_tail);
  if (run.consumed == 0) {
    return unexpected<parse_error>(parse_error::not_a_number);
  }
  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }

  const span<const char> tail = digits.subspan(run.consumed);
  return parsed<T>{detail::signed_value<T>(run.value, negative), tail};
}

/// @brief `try_parse_int`, and where the number ended, whatever the result.
/// @param text Characters to read.
/// @param[out] rest As for `try_parse_uint(text, rest)`. A `-` with no digit
///        after it is `not_a_number`, so @p rest still starts at the `-`.
/// @return As `try_parse_int(text)`.
template <typename T>
METL_NODISCARD constexpr expected<parsed<T>, parse_error> try_parse_int(span<const char> text,
                                                                        span<const char>& rest) noexcept {
  static_assert(detail::is_plain_integer_v<T>,
                "try_parse_int produces an integer: bool and the character types are excluded "
                "because reading them as numbers is almost never what was meant");
  static_assert(std::is_signed_v<T>,
                "try_parse_int produces a SIGNED value. Use try_parse_uint for an unsigned "
                "field, so that a leading '-' is refused rather than wrapped");
  if (text.empty()) {
    rest = text;
    return unexpected<parse_error>(parse_error::empty);
  }
  const bool negative = text[0] == '-';
  const span<const char> digits = negative ? text.subspan(std::size_t{1}) : text;

  // A runtime select between constants, rather than a runtime divide.
  using positive_t = detail::parse_limits<T>;
  using negative_t = detail::parse_negative_limits<T>;
  const auto limit_head = negative ? negative_t::head : positive_t::head;
  const auto limit_tail = negative ? negative_t::tail : positive_t::tail;
  const auto run = detail::fold_decimal(digits, limit_head, limit_tail);
  if (run.consumed == 0) {
    rest = text;
    return unexpected<parse_error>(parse_error::not_a_number);
  }
  rest = digits.subspan(run.consumed);
  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }

  const span<const char> tail = digits.subspan(run.consumed);
  return parsed<T>{detail::signed_value<T>(run.value, negative), tail};
}

/// @brief Read a signed decimal number from the front of @p text.
/// @tparam T The signed integer type to produce.
/// @param text Characters to read.
/// @return The value and the characters after it.
/// @pre @p text starts with a number that fits in `T`; anything else asserts and
///      aborts.
/// @warning Same warning as `parse_uint`: for text you control only. Untrusted
///          input goes through `try_parse_int`.
template <typename T>
METL_NODISCARD constexpr parsed<T> parse_int(span<const char> text) noexcept {
  const expected<parsed<T>, parse_error> result = try_parse_int<T>(text);
  METL_HARDEN(result.has_value());
  return result.value();
}

// ---------------------------------------------------------------------------
// Hex
// ---------------------------------------------------------------------------

/// @brief Read an unsigned hex number from the front of @p text.
/// @tparam T The unsigned integer type to produce; must be named explicitly.
/// @param text Characters to read.
/// @return The value and the characters after it, or a `parse_error`.
/// @note **No `0x` prefix is accepted**, exactly as `metl::format_hex` writes
///       none. A caller framing a protocol field must not have one appear, and a
///       caller that wants one strips it: `text.subspan(2)`.
/// @note Both letter cases are accepted, because `format_hex` can emit either.
/// @note No sign is accepted; hex fields are bit patterns.
template <typename T>
METL_NODISCARD constexpr expected<parsed<T>, parse_error> try_parse_hex(span<const char> text) noexcept {
  static_assert(detail::is_plain_integer_v<T>,
                "try_parse_hex produces an integer: bool and the character types are excluded "
                "because reading them as numbers is almost never what was meant");
  static_assert(std::is_unsigned_v<T>,
                "try_parse_hex produces an UNSIGNED value; a hex field is a bit pattern. Cast "
                "to the signed type whose width you actually mean");

  if (text.empty()) {
    return unexpected<parse_error>(parse_error::empty);
  }
  const auto run = detail::fold_hex(text, detail::parse_limits<T>::hex_head);
  if (run.consumed == 0) {
    return unexpected<parse_error>(parse_error::not_a_number);
  }
  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }
  return parsed<T>{static_cast<T>(run.value), text.subspan(run.consumed)};
}

/// @brief `try_parse_hex`, and where the number ended, whatever the result.
/// @param text Characters to read.
/// @param[out] rest As for `try_parse_uint(text, rest)`.
/// @return As `try_parse_hex(text)`.
template <typename T>
METL_NODISCARD constexpr expected<parsed<T>, parse_error> try_parse_hex(span<const char> text,
                                                                        span<const char>& rest) noexcept {
  static_assert(detail::is_plain_integer_v<T>,
                "try_parse_hex produces an integer: bool and the character types are excluded "
                "because reading them as numbers is almost never what was meant");
  static_assert(std::is_unsigned_v<T>,
                "try_parse_hex produces an UNSIGNED value; a hex field is a bit pattern. Cast "
                "to the signed type whose width you actually mean");
  if (text.empty()) {
    rest = text;
    return unexpected<parse_error>(parse_error::empty);
  }
  const auto run = detail::fold_hex(text, detail::parse_limits<T>::hex_head);
  if (run.consumed == 0) {
    rest = text;
    return unexpected<parse_error>(parse_error::not_a_number);
  }
  rest = text.subspan(run.consumed);
  if (run.overflowed) {
    return unexpected<parse_error>(parse_error::out_of_range);
  }
  return parsed<T>{static_cast<T>(run.value), text.subspan(run.consumed)};
}

/// @brief Read an unsigned hex number from the front of @p text.
/// @tparam T The unsigned integer type to produce.
/// @param text Characters to read.
/// @return The value and the characters after it.
/// @pre @p text starts with a hex number that fits in `T`; anything else asserts
///      and aborts.
/// @warning Same warning as `parse_uint`: for text you control only. Untrusted
///          input goes through `try_parse_hex`.
template <typename T>
METL_NODISCARD constexpr parsed<T> parse_hex(span<const char> text) noexcept {
  const expected<parsed<T>, parse_error> result = try_parse_hex<T>(text);
  METL_HARDEN(result.has_value());
  return result.value();
}

METL_DETAIL_ABI_END
}  // namespace metl
