#include <cstdint>
#include <type_traits>

#include <metl/bitfield.hpp>

namespace {

// CTRL register layout:
//   [31:28] MODE   (4 bits)
//   [27:16] PRESCALER (12 bits)
//   [15: 8] STATUS (8 bits)
//   [ 7: 0] FLAGS  (8 bits)
using mode_field = metl::bitfield_u32<28, 4>;
using prescaler_field = metl::bitfield_u32<16, 12>;
using status_field = metl::bitfield_u32<8, 8>;
using flags_field = metl::bitfield_u32<0, 8>;

// A field as wide as a 64-bit register, and a one-bit field at the top of a
// register narrower than int.
using full_u64 = metl::bitfield<0, 64, std::uint64_t>;
using top_u16 = metl::bitfield<15, 1, std::uint16_t>;
constexpr std::uint64_t kAll64 = ~std::uint64_t{0};
static_assert(full_u64::mask == kAll64 && full_u64::fits(kAll64), "every value fits a full-width field");
static_assert(full_u64::extract(kAll64) == kAll64 && full_u64::insert(5u, kAll64) == kAll64 &&
                  full_u64::encode(kAll64) == kAll64,
              "a full-width field is the whole register");
static_assert(top_u16::mask == 0x8000u && top_u16::extract(0x8000u) == 1u && top_u16::extract(0x7fffu) == 0u,
              "the top bit reads as 0 or 1");
static_assert(top_u16::insert(0x7fffu, 1u) == 0xffffu && top_u16::insert(0xffffu, 0u) == 0x7fffu &&
                  top_u16::encode(1u) == 0x8000u && !top_u16::fits(2u),
              "writing the top bit leaves the others");

constexpr bool static_checks() {
  if (mode_field::mask != 0xf0000000u) {
    return false;
  }
  if (prescaler_field::mask != 0x0fff0000u) {
    return false;
  }
  if (status_field::mask != 0x0000ff00u) {
    return false;
  }
  if (flags_field::mask != 0x000000ffu) {
    return false;
  }

  // extract: pull the field out of a register snapshot.
  constexpr std::uint32_t reg = 0xa5cd1234u;
  if (mode_field::extract(reg) != 0xau) {
    return false;
  }
  if (prescaler_field::extract(reg) != 0x5cdu) {
    return false;
  }
  if (status_field::extract(reg) != 0x12u) {
    return false;
  }
  if (flags_field::extract(reg) != 0x34u) {
    return false;
  }

  // encode: shift a value to the field's position, masked.
  if (mode_field::encode(0xau) != 0xa0000000u) {
    return false;
  }

  // insert: replace only the selected field, preserve others.
  constexpr std::uint32_t base = 0x12345678u;
  if (mode_field::insert(base, 0x7u) != 0x72345678u) {
    return false;
  }
  if (flags_field::insert(base, 0xaau) != 0x123456aau) {
    return false;
  }

  // Full-width field: 32-bit-wide bitfield over a 32-bit register.
  using full_field = metl::bitfield_u32<0, 32>;
  if (full_field::mask != 0xffffffffu) {
    return false;
  }
  if (full_field::extract(0xdeadbeefu) != 0xdeadbeefu) {
    return false;
  }

  // u8 alias.
  using nibble_field = metl::bitfield_u8<4, 4>;
  if (nibble_field::mask != 0xf0u) {
    return false;
  }
  if (nibble_field::extract(static_cast<std::uint8_t>(0xa5u)) != 0xau) {
    return false;
  }

  // u64 alias with high LSB.
  using high_field = metl::bitfield_u64<56, 8>;
  if (high_field::mask != 0xff00000000000000ull) {
    return false;
  }
  if (high_field::extract(0xab00000000000000ull) != 0xabull) {
    return false;
  }

  return true;
}

static_assert(static_checks(), "bitfield constexpr checks failed");

enum class clock_source : std::uint32_t {
  internal = 0,
  external = 1,
  pll = 2,
  reserved = 3,
};

using clksrc_field = metl::bitfield_u32<24, 2>;

constexpr bool enum_checks() {
  if (clksrc_field::encode_enum(clock_source::pll) != 0x02000000u) {
    return false;
  }
  if (clksrc_field::extract_enum<clock_source>(0x02000000u) != clock_source::pll) {
    return false;
  }
  return true;
}

static_assert(enum_checks(), "bitfield enum checks failed");

// fits: the boundary on both sides, and a full-width field, where every value
// fits.
using narrow_field = metl::bitfield_u32<4, 3>;
using full_word_field = metl::bitfield_u32<0, 32>;
static_assert(narrow_field::fits(0u) && narrow_field::fits(7u), "a value within Width fits");
static_assert(!narrow_field::fits(8u) && !narrow_field::fits(0xffffffffu), "a value past Width does not fit");
static_assert(full_word_field::fits(0xffffffffu), "every value fits a full-width field");

// A too-wide value is not a constant expression (#167): substituted into a
// template argument, insert and encode drop the overload instead of masking.
template <std::uint32_t V, typename = std::integral_constant<std::uint32_t, narrow_field::insert(0u, V)>>
constexpr bool insert_is_constant(int) {
  return true;
}
template <std::uint32_t>
constexpr bool insert_is_constant(long) {
  return false;
}
template <std::uint32_t V, typename = std::integral_constant<std::uint32_t, narrow_field::encode(V)>>
constexpr bool encode_is_constant(int) {
  return true;
}
template <std::uint32_t>
constexpr bool encode_is_constant(long) {
  return false;
}
static_assert(insert_is_constant<7u>(0) && encode_is_constant<7u>(0),
              "a value that fits is a constant expression");
static_assert(!insert_is_constant<8u>(0) && !encode_is_constant<9u>(0),
              "a too-wide value must not be a constant expression");

// An enum wider than the storage word is checked before it is narrowed to it:
// 257 in a std::uint8_t is 1, which fits (#797).
enum class wide_code : std::uint16_t { valid = 1, past_field = 8, past_storage = 257 };
enum class signed_code : std::int8_t { minus_one = -1 };
using byte_field = metl::bitfield_u8<2, 3>;
template <typename Field, auto V, typename = std::integral_constant<unsigned, Field::encode_enum(V)>>
constexpr bool encode_enum_is_constant(int) {
  return true;
}
template <typename Field, auto V>
constexpr bool encode_enum_is_constant(long) {
  return false;
}
static_assert(encode_enum_is_constant<byte_field, wide_code::valid>(0) &&
                  byte_field::encode_enum(wide_code::valid) == 4u,
              "an enum value that fits is a constant expression");
static_assert(!encode_enum_is_constant<byte_field, wide_code::past_field>(0) &&
                  !encode_enum_is_constant<byte_field, wide_code::past_storage>(0),
              "a too-wide enum value must not be a constant expression");
// A negative enumerator that the storage word represents bit for bit still fits
// a full-width field.
static_assert(metl::bitfield_u8<0, 8>::encode_enum(signed_code::minus_one) == 0xffu,
              "a negative enum value keeps its bits in a full-width field");

}  // namespace

int main() {
  // Runtime confirmation, in case host evaluates differently than constexpr.
  std::uint32_t reg = 0u;
  reg = mode_field::insert(reg, 0x3u);
  reg = prescaler_field::insert(reg, 0xabcu);
  reg = flags_field::insert(reg, 0x42u);

  if (mode_field::extract(reg) != 0x3u) {
    return 1;
  }
  if (prescaler_field::extract(reg) != 0xabcu) {
    return 2;
  }
  if (flags_field::extract(reg) != 0x42u) {
    return 3;
  }
  if (status_field::extract(reg) != 0u) {
    return 4;
  }

  // encode and the enum forms, checked above only inside static_assert, on a
  // run-time word.
  std::uint32_t clock_reg = 0u;
  clock_reg = clksrc_field::insert(clock_reg, 0x2u);
  const clock_source source = clksrc_field::extract_enum<clock_source>(clock_reg);
  if (source != clock_source::pll) {
    return 5;
  }
  if (clksrc_field::encode_enum(source) != 0x02000000u) {
    return 6;
  }
  if (mode_field::encode(mode_field::extract(reg)) != 0x30000000u) {
    return 7;
  }

  // At run time a too-wide value is masked, as before, at every hardening
  // level: bitfield<4, 3>::insert(0, 9) keeps the field's low 3 bits, 1.
  volatile std::uint32_t wide = 9u;
  if (narrow_field::insert(0u, wide) != 0x10u || narrow_field::encode(wide) != 0x10u) {
    return 8;
  }
  if (narrow_field::fits(wide)) {
    return 9;
  }
  // fits is a run-time check too, before an insert that would mask: at the
  // boundary, and on a full-width field, where every value fits.
  volatile std::uint32_t widest_narrow = 7u;
  volatile std::uint32_t all_ones = 0xffffffffu;
  if (!narrow_field::fits(widest_narrow) || !full_word_field::fits(all_ones)) {
    return 10;
  }
  volatile wide_code run_time_code = wide_code::past_storage;
  if (byte_field::encode_enum(static_cast<wide_code>(run_time_code)) != 4u) {
    return 11;
  }

  return 0;
}
