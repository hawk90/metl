#include "metl/parse.hpp"

#include "metl_check.hpp"

#include "metl/format.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace {

/// A span over a string literal, WITHOUT its NUL. Every test here goes through
/// this, because the header's whole position is that the input is a span and not
/// a terminated string -- a test that quietly relied on a '\0' being one past
/// the end would be testing something the API does not promise.
constexpr metl::span<const char> text_of(const char* literal, std::size_t length) noexcept {
  return metl::span<const char>(literal, length);
}

#define TEXT(literal) text_of(literal, sizeof(literal) - 1)

template <typename T>
bool tail_is(const metl::parsed<T>& result, const char* expected) {
  const std::size_t length = std::strlen(expected);
  if (result.tail.size() != length) {
    return false;
  }
  for (std::size_t i = 0; i < length; ++i) {
    if (result.tail[i] != expected[i]) {
      return false;
    }
  }
  return true;
}

/// Both forms of a parser on one text: the same result, and `rest` where the
/// text after the first @p used characters starts (#765).
#define CHECK_REST(parse, T, literal, used)                    \
  do {                                                         \
    const auto text = TEXT(literal);                           \
    const auto plain = metl::parse<T>(text);                   \
    metl::span<const char> rest;                               \
    const auto with_rest = metl::parse<T>(text, rest);         \
    CHECK(rest.data() == text.data() + (used));                \
    CHECK_EQ(rest.size(), text.size() - (used));               \
    CHECK_EQ(with_rest.has_value(), plain.has_value());        \
    if (plain.has_value() && with_rest.has_value()) {          \
      CHECK(with_rest->value == plain->value);                 \
      CHECK(with_rest->tail.data() == rest.data());            \
      CHECK_EQ(with_rest->tail.size(), rest.size());           \
    } else if (!plain.has_value() && !with_rest.has_value()) { \
      CHECK(with_rest.error() == plain.error());               \
    }                                                          \
  } while (false)

void rest_on_every_result() {
  // A number, and one that does not fit: past its digits.
  CHECK_REST(try_parse_uint, std::uint8_t, "255,1", 3u);
  CHECK_REST(try_parse_uint, std::uint8_t, "256,1", 3u);
  CHECK_REST(try_parse_uint, std::uint8_t, "99999999999999999999999", 23u);
  CHECK_REST(try_parse_int, std::int8_t, "127;", 3u);
  CHECK_REST(try_parse_int, std::int8_t, "128;", 3u);
  CHECK_REST(try_parse_int, std::int8_t, "-128;", 4u);
  CHECK_REST(try_parse_int, std::int8_t, "-129;", 4u);
  CHECK_REST(try_parse_int, std::int8_t, "-7;", 2u);
  CHECK_REST(try_parse_hex, std::uint8_t, "fF g", 2u);
  CHECK_REST(try_parse_hex, std::uint8_t, "1fFg", 3u);
  // Not a number: nothing is taken, the sign included.
  CHECK_REST(try_parse_uint, std::uint8_t, "x1", 0u);
  CHECK_REST(try_parse_uint, std::uint8_t, "-1", 0u);
  CHECK_REST(try_parse_int, std::int8_t, "-", 0u);
  CHECK_REST(try_parse_int, std::int8_t, "-x", 0u);
  CHECK_REST(try_parse_hex, std::uint8_t, "g", 0u);
  CHECK_REST(try_parse_uint, std::uint8_t, "", 0u);
  CHECK_REST(try_parse_int, std::int8_t, "", 0u);
  CHECK_REST(try_parse_hex, std::uint8_t, "", 0u);
}

// The reason for the second form: one oversized field does not end the list.
// The span read from is also the one updated.
void a_list_goes_on_after_an_oversized_number() {
  metl::span<const char> line = TEXT("12,99999999999,5");
  unsigned sum = 0;
  int oversized = 0;
  int fields = 0;
  while (!line.empty()) {
    const auto field = metl::try_parse_uint<std::uint16_t>(line, line);
    if (field) {
      sum += field->value;
    } else if (field.error() == metl::parse_error::out_of_range) {
      ++oversized;
    } else {
      break;
    }
    ++fields;
    line = line.empty() ? line : line.subspan(std::size_t{1});
  }
  CHECK(line.empty());
  CHECK_EQ(fields, 3);
  CHECK_EQ(oversized, 1);
  CHECK_EQ(sum, 17u);
}

}  // namespace

int main() {
  rest_on_every_result();
  a_list_goes_on_after_an_oversized_number();

  // ---------------------------------------------------------------------
  // Unsigned decimal: value, tail, and the digit-count boundaries.
  // ---------------------------------------------------------------------
  {
    const auto zero = metl::try_parse_uint<std::uint32_t>(TEXT("0"));
    CHECK(zero.has_value());
    CHECK_EQ(zero->value, 0u);
    CHECK(zero->tail.empty());

    const auto plain = metl::try_parse_uint<std::uint32_t>(TEXT("12345"));
    CHECK(plain.has_value());
    CHECK_EQ(plain->value, 12345u);
    CHECK(plain->tail.empty());

    // Leading zeros are digits, not an error and not octal.
    const auto padded = metl::try_parse_uint<std::uint32_t>(TEXT("007"));
    CHECK(padded.has_value());
    CHECK_EQ(padded->value, 7u);

    // The tail is what makes scanning a line possible.
    const auto scanned = metl::try_parse_uint<std::uint16_t>(TEXT("21.5C"));
    CHECK(scanned.has_value());
    CHECK_EQ(scanned->value, 21u);
    CHECK(tail_is(*scanned, ".5C"));

    const auto full = metl::try_parse_uint<std::uint64_t>(TEXT("18446744073709551615"));
    CHECK(full.has_value());
    CHECK_EQ(full->value, std::numeric_limits<std::uint64_t>::max());
  }

  // ---------------------------------------------------------------------
  // Unsigned decimal: every way it can fail, each distinguishable.
  // ---------------------------------------------------------------------
  {
    const auto empty = metl::try_parse_uint<std::uint32_t>(metl::span<const char>());
    CHECK(!empty.has_value());
    CHECK(empty.error() == metl::parse_error::empty);
    // The signed and hex forms refuse empty input the same way.
    const auto empty_int = metl::try_parse_int<std::int32_t>(metl::span<const char>());
    CHECK(!empty_int.has_value());
    CHECK(empty_int.error() == metl::parse_error::empty);
    const auto empty_hex = metl::try_parse_hex<std::uint32_t>(metl::span<const char>());
    CHECK(!empty_hex.has_value());
    CHECK(empty_hex.error() == metl::parse_error::empty);

    const auto garbage = metl::try_parse_uint<std::uint32_t>(TEXT("abc"));
    CHECK(!garbage.has_value());
    CHECK(garbage.error() == metl::parse_error::not_a_number);

    // Whitespace is NOT skipped: a field with a space in front is a different
    // field, and the header says so.
    const auto spaced = metl::try_parse_uint<std::uint32_t>(TEXT(" 7"));
    CHECK(!spaced.has_value());
    CHECK(spaced.error() == metl::parse_error::not_a_number);

    // No sign is accepted for an unsigned field, not even '+'.
    const auto plus = metl::try_parse_uint<std::uint32_t>(TEXT("+7"));
    CHECK(!plus.has_value());
    CHECK(plus.error() == metl::parse_error::not_a_number);

    const auto minus = metl::try_parse_uint<std::uint32_t>(TEXT("-7"));
    CHECK(!minus.has_value());
    CHECK(minus.error() == metl::parse_error::not_a_number);
  }

  // ---------------------------------------------------------------------
  // Overflow is REPORTED, never wrapped. This is the property that makes the
  // type safe to point at a wire, so it is checked at each width's edge.
  // ---------------------------------------------------------------------
  {
    const auto max_u8 = metl::try_parse_uint<std::uint8_t>(TEXT("255"));
    CHECK(max_u8.has_value());
    CHECK_EQ(max_u8->value, std::uint8_t{255});

    const auto over_u8 = metl::try_parse_uint<std::uint8_t>(TEXT("256"));
    CHECK(!over_u8.has_value());
    CHECK(over_u8.error() == metl::parse_error::out_of_range);

    const auto max_u16 = metl::try_parse_uint<std::uint16_t>(TEXT("65535"));
    CHECK(max_u16.has_value());
    CHECK_EQ(max_u16->value, std::uint16_t{65535});

    const auto over_u16 = metl::try_parse_uint<std::uint16_t>(TEXT("65536"));
    CHECK(!over_u16.has_value());
    CHECK(over_u16.error() == metl::parse_error::out_of_range);

    const auto over_u64 = metl::try_parse_uint<std::uint64_t>(TEXT("18446744073709551616"));
    CHECK(!over_u64.has_value());
    CHECK(over_u64.error() == metl::parse_error::out_of_range);

    // Far past the end, so the fold has to survive many overflowing digits
    // rather than just one.
    const auto absurd = metl::try_parse_uint<std::uint32_t>(TEXT("999999999999999999999999999999"));
    CHECK(!absurd.has_value());
    CHECK(absurd.error() == metl::parse_error::out_of_range);
  }

  // ---------------------------------------------------------------------
  // Signed decimal, including the asymmetric minimum. `-min()` does not exist,
  // so this is the case a naive implementation gets wrong.
  // ---------------------------------------------------------------------
  {
    const auto positive = metl::try_parse_int<std::int32_t>(TEXT("42"));
    CHECK(positive.has_value());
    CHECK_EQ(positive->value, 42);

    const auto negative = metl::try_parse_int<std::int32_t>(TEXT("-42"));
    CHECK(negative.has_value());
    CHECK_EQ(negative->value, -42);

    const auto negative_zero = metl::try_parse_int<std::int32_t>(TEXT("-0"));
    CHECK(negative_zero.has_value());
    CHECK_EQ(negative_zero->value, 0);

    const auto min_i16 = metl::try_parse_int<std::int16_t>(TEXT("-32768"));
    CHECK(min_i16.has_value());
    CHECK_EQ(min_i16->value, std::numeric_limits<std::int16_t>::min());

    const auto max_i16 = metl::try_parse_int<std::int16_t>(TEXT("32767"));
    CHECK(max_i16.has_value());
    CHECK_EQ(max_i16->value, std::numeric_limits<std::int16_t>::max());

    // One past the positive edge, and one past the negative edge. The negative
    // limit is larger by one, so these two must NOT share a bound.
    const auto over_i16 = metl::try_parse_int<std::int16_t>(TEXT("32768"));
    CHECK(!over_i16.has_value());
    CHECK(over_i16.error() == metl::parse_error::out_of_range);

    const auto under_i16 = metl::try_parse_int<std::int16_t>(TEXT("-32769"));
    CHECK(!under_i16.has_value());
    CHECK(under_i16.error() == metl::parse_error::out_of_range);

    const auto min_i64 = metl::try_parse_int<std::int64_t>(TEXT("-9223372036854775808"));
    CHECK(min_i64.has_value());
    CHECK_EQ(min_i64->value, std::numeric_limits<std::int64_t>::min());

    // A lone sign is not a number.
    const auto lone = metl::try_parse_int<std::int32_t>(TEXT("-"));
    CHECK(!lone.has_value());
    CHECK(lone.error() == metl::parse_error::not_a_number);

    // '+' is refused, matching std::from_chars.
    const auto plus = metl::try_parse_int<std::int32_t>(TEXT("+42"));
    CHECK(!plus.has_value());
    CHECK(plus.error() == metl::parse_error::not_a_number);

    const auto with_tail = metl::try_parse_int<std::int32_t>(TEXT("-15,rest"));
    CHECK(with_tail.has_value());
    CHECK_EQ(with_tail->value, -15);
    CHECK(tail_is(*with_tail, ",rest"));
  }

  // ---------------------------------------------------------------------
  // Hex: both letter cases, no 0x prefix, overflow reported.
  // ---------------------------------------------------------------------
  {
    const auto lower = metl::try_parse_hex<std::uint32_t>(TEXT("deadbeef"));
    CHECK(lower.has_value());
    CHECK_EQ(lower->value, 0xdeadbeefu);

    const auto upper = metl::try_parse_hex<std::uint32_t>(TEXT("DEADBEEF"));
    CHECK(upper.has_value());
    CHECK_EQ(upper->value, 0xdeadbeefu);

    const auto mixed = metl::try_parse_hex<std::uint32_t>(TEXT("DeAdBeEf"));
    CHECK(mixed.has_value());
    CHECK_EQ(mixed->value, 0xdeadbeefu);

    // No prefix is accepted: "0x1f" parses the 0 and stops at 'x'.
    const auto prefixed = metl::try_parse_hex<std::uint32_t>(TEXT("0x1f"));
    CHECK(prefixed.has_value());
    CHECK_EQ(prefixed->value, 0u);
    CHECK(tail_is(*prefixed, "x1f"));

    // ...and stripping it yourself is the documented one-liner.
    const auto stripped = metl::try_parse_hex<std::uint32_t>(TEXT("0x1f").subspan(2));
    CHECK(stripped.has_value());
    CHECK_EQ(stripped->value, 0x1fu);

    const auto max_u16 = metl::try_parse_hex<std::uint16_t>(TEXT("ffff"));
    CHECK(max_u16.has_value());
    CHECK_EQ(max_u16->value, std::uint16_t{0xffff});

    const auto over_u16 = metl::try_parse_hex<std::uint16_t>(TEXT("10000"));
    CHECK(!over_u16.has_value());
    CHECK(over_u16.error() == metl::parse_error::out_of_range);

    // The limit of every unsigned width ends in hex F, so the last digit is
    // never compared: at the limit's head any digit fits, past it none does.
    // uint8_t folds in a wider accumulator, uint64_t in its own width.
    const auto max_u8 = metl::try_parse_hex<std::uint8_t>(TEXT("ff"));
    CHECK(max_u8.has_value());
    CHECK_EQ(max_u8->value, std::uint8_t{0xff});
    CHECK(metl::try_parse_hex<std::uint8_t>(TEXT("100")).error() == metl::parse_error::out_of_range);

    const auto max_u64 = metl::try_parse_hex<std::uint64_t>(TEXT("ffffffffffffffff"));
    CHECK(max_u64.has_value());
    CHECK_EQ(max_u64->value, ~std::uint64_t{0});
    CHECK(metl::try_parse_hex<std::uint64_t>(TEXT("10000000000000000")).error() ==
          metl::parse_error::out_of_range);

    const auto garbage = metl::try_parse_hex<std::uint32_t>(TEXT("ghi"));
    CHECK(!garbage.has_value());
    CHECK(garbage.error() == metl::parse_error::not_a_number);
  }

  // ---------------------------------------------------------------------
  // Round trip with metl/format.hpp. These are mirrors, so anything format
  // writes must parse back to the value it started from -- including the
  // boundaries each type gets wrong first.
  // ---------------------------------------------------------------------
  {
    char buf[32];
    const metl::span<char> out(buf, sizeof buf);

    const std::uint64_t unsigned_cases[] = {
        0u, 1u, 9u, 10u, 255u, 256u, 65535u, 65536u, 4294967295u, std::numeric_limits<std::uint64_t>::max()};
    for (std::uint64_t value : unsigned_cases) {
      const metl::span<char> written = metl::format_uint(out, value);
      const auto read =
          metl::try_parse_uint<std::uint64_t>(metl::span<const char>(written.data(), written.size()));
      CHECK(read.has_value());
      CHECK_EQ(read->value, value);
      CHECK(read->tail.empty());
    }

    const std::int64_t signed_cases[] = {0,
                                         1,
                                         -1,
                                         127,
                                         -128,
                                         32767,
                                         -32768,
                                         std::numeric_limits<std::int64_t>::max(),
                                         std::numeric_limits<std::int64_t>::min()};
    for (std::int64_t value : signed_cases) {
      const metl::span<char> written = metl::format_int(out, value);
      const auto read =
          metl::try_parse_int<std::int64_t>(metl::span<const char>(written.data(), written.size()));
      CHECK(read.has_value());
      CHECK_EQ(read->value, value);
      CHECK(read->tail.empty());
    }

    const std::uint32_t hex_cases[] = {0u, 1u, 0xfu, 0x10u, 0xdeadbeefu, 0xffffffffu};
    for (std::uint32_t value : hex_cases) {
      for (metl::hex_case letters : {metl::hex_case::lower, metl::hex_case::upper}) {
        const metl::span<char> written = metl::format_hex(out, value, 0, letters);
        const auto read =
            metl::try_parse_hex<std::uint32_t>(metl::span<const char>(written.data(), written.size()));
        CHECK(read.has_value());
        CHECK_EQ(read->value, value);
        CHECK(read->tail.empty());
      }
    }
  }

  // ---------------------------------------------------------------------
  // The asserting forms, on text the caller controls.
  // ---------------------------------------------------------------------
  {
    CHECK_EQ(metl::parse_uint<std::uint16_t>(TEXT("4095")).value, std::uint16_t{4095});
    CHECK_EQ(metl::parse_int<std::int16_t>(TEXT("-4095")).value, std::int16_t{-4095});
    CHECK_EQ(metl::parse_hex<std::uint16_t>(TEXT("0fff")).value, std::uint16_t{0x0fff});
  }

  // ---------------------------------------------------------------------
  // The arithmetic core IS constant-evaluable, even though the public
  // functions are not: they return metl::expected, whose storage is laundered
  // aligned storage rather than a union (expected.hpp says so at its
  // storage_union, which records the rewrite as deferred). Testing the
  // fold at compile time means the day that rewrite lands, the part that has to
  // keep working is already covered.
  // ---------------------------------------------------------------------
  {
    constexpr bool folded = []() constexpr {
      const char digits[] = {'4', '0', '9', '5', 'z'};
      const auto run = metl::detail::fold_decimal<unsigned>(metl::span<const char>(digits, 5), 6553u, 5u);
      return run.value == 4095u && run.consumed == 4 && !run.overflowed;
    }();
    static_assert(folded, "the decimal fold must be usable in a constant expression");
    CHECK(folded);

    constexpr bool rejected = []() constexpr {
      const char digits[] = {'6', '5', '5', '3', '6'};
      const auto run = metl::detail::fold_decimal<unsigned>(metl::span<const char>(digits, 5), 6553u, 5u);
      return run.overflowed && run.consumed == 5;
    }();
    static_assert(rejected, "overflow must be detectable in a constant expression");
    CHECK(rejected);

    // Overflow keeps consuming digits, so `consumed` still spans the whole
    // number and a caller resuming at the tail does not restart mid-number.
    constexpr bool consumed_all = []() constexpr {
      const char digits[] = {'9', '9', '9', '9', '9', '9', ','};
      const auto run = metl::detail::fold_decimal<unsigned>(metl::span<const char>(digits, 7), 25u, 5u);
      return run.overflowed && run.consumed == 6;
    }();
    static_assert(consumed_all, "an overflowing run must still consume all of its digits");
    CHECK(consumed_all);

    constexpr bool hex_folded = []() constexpr {
      const char digits[] = {'f', 'F', '0', 'g'};
      const auto run = metl::detail::fold_hex<unsigned>(metl::span<const char>(digits, 4), 0xfffu);
      return run.value == 0xff0u && run.consumed == 3 && !run.overflowed;
    }();
    static_assert(hex_folded, "the hex fold must be usable in a constant expression");
    CHECK(hex_folded);
  }

#if METL_DETAIL_CONSTEXPR_LIFETIME
  // ---------------------------------------------------------------------
  // C++20: the public parsers are constant-evaluable, so a table of text is
  // parsed at build time (#430). A constant expression that returns an
  // `expected` must also destroy it, so this needs a constexpr ~expected.
  // ---------------------------------------------------------------------
  {
    static constexpr char decimal[] = {'4', '2', ','};
    constexpr auto u16 = metl::try_parse_uint<std::uint16_t>(metl::span<const char>(decimal, 3));
    static_assert(u16.has_value() && u16->value == 42u && u16->tail.size() == 1,
                  "try_parse_uint must be usable in a constant expression");

    static constexpr char negative[] = {'-', '1', '2', '8'};
    constexpr auto i8 = metl::try_parse_int<std::int8_t>(metl::span<const char>(negative, 4));
    static_assert(i8.has_value() && i8->value == -128,
                  "try_parse_int must be usable in a constant expression");

    static constexpr char hex[] = {'f', 'F'};
    constexpr auto u8 = metl::try_parse_hex<std::uint8_t>(metl::span<const char>(hex, 2));
    static_assert(u8.has_value() && u8->value == 0xffu,
                  "try_parse_hex must be usable in a constant expression");

    // An error is a constant too: a bad entry in a table fails the build.
    static constexpr char over[] = {'2', '5', '6'};
    constexpr auto overflow = metl::try_parse_uint<std::uint8_t>(metl::span<const char>(over, 3));
    static_assert(!overflow.has_value() && overflow.error() == metl::parse_error::out_of_range,
                  "a parse error must be usable in a constant expression");

    static_assert(metl::parse_uint<std::uint16_t>(metl::span<const char>(decimal, 3)).value == 42u,
                  "the asserting parse_uint must be usable in a constant expression");

    CHECK(u16.has_value());
    CHECK_EQ(i8->value, -128);
  }
#endif

  return metl_test::exit_code();
}
