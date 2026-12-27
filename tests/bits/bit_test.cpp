#include "metl_check.hpp"

#include <cstdint>
#include <type_traits>
#include <utility>

#include <metl/bit.hpp>

namespace {

// bool and the character types are refused (#167): they are unsigned integers
// to the language, not to the caller.
template <typename T, typename = void>
struct popcount_accepts : std::false_type {};
template <typename T>
struct popcount_accepts<T, std::void_t<decltype(metl::popcount(std::declval<T>()))>> : std::true_type {};
static_assert(popcount_accepts<unsigned char>::value && popcount_accepts<std::uint64_t>::value,
              "popcount takes every unsigned integer type");
static_assert(!popcount_accepts<bool>::value && !popcount_accepts<char16_t>::value &&
                  !popcount_accepts<char32_t>::value && !popcount_accepts<wchar_t>::value &&
                  !popcount_accepts<char>::value,
              "popcount refuses bool and the character types");

constexpr bool static_checks() {
  if (metl::popcount<std::uint32_t>(0b10110100u) != 4) {
    return false;
  }

  if (!metl::has_single_bit<std::uint32_t>(8u) || metl::has_single_bit<std::uint32_t>(10u)) {
    return false;
  }

  if (metl::countl_zero<std::uint8_t>(0x10u) != 3) {
    return false;
  }

  if (metl::countr_zero<std::uint32_t>(0b1011000u) != 3) {
    return false;
  }

  if (metl::bit_width<std::uint32_t>(17u) != 5) {
    return false;
  }

  if (metl::bit_floor<std::uint32_t>(19u) != 16u) {
    return false;
  }

  if (metl::bit_ceil<std::uint32_t>(19u) != 32u) {
    return false;
  }

  // --- Edge cases: zero, all-ones, single MSB/LSB bit, per supported width ---

  // popcount at the extremes for every width.
  if (metl::popcount<std::uint8_t>(0u) != 0 || metl::popcount<std::uint8_t>(0xffu) != 8) {
    return false;
  }
  if (metl::popcount<std::uint16_t>(0u) != 0 || metl::popcount<std::uint16_t>(0xffffu) != 16) {
    return false;
  }
  if (metl::popcount<std::uint32_t>(0u) != 0 || metl::popcount<std::uint32_t>(0xffffffffu) != 32) {
    return false;
  }
  if (metl::popcount<std::uint64_t>(0u) != 0 || metl::popcount<std::uint64_t>(0xffffffffffffffffull) != 64) {
    return false;
  }

  // countl_zero: 0 -> full width, single MSB -> 0, single LSB -> width-1.
  if (metl::countl_zero<std::uint8_t>(0u) != 8 || metl::countl_zero<std::uint8_t>(0x80u) != 0 ||
      metl::countl_zero<std::uint8_t>(0x01u) != 7) {
    return false;
  }
  if (metl::countl_zero<std::uint16_t>(0u) != 16 || metl::countl_zero<std::uint16_t>(0x8000u) != 0 ||
      metl::countl_zero<std::uint16_t>(0x0001u) != 15) {
    return false;
  }
  if (metl::countl_zero<std::uint32_t>(0u) != 32 || metl::countl_zero<std::uint32_t>(0x80000000u) != 0 ||
      metl::countl_zero<std::uint32_t>(0x00000001u) != 31) {
    return false;
  }
  if (metl::countl_zero<std::uint64_t>(0u) != 64 ||
      metl::countl_zero<std::uint64_t>(0x8000000000000000ull) != 0 ||
      metl::countl_zero<std::uint64_t>(0x0000000000000001ull) != 63) {
    return false;
  }

  // countr_zero: 0 -> full width, single LSB -> 0, single MSB -> width-1.
  if (metl::countr_zero<std::uint8_t>(0u) != 8 || metl::countr_zero<std::uint8_t>(0x01u) != 0 ||
      metl::countr_zero<std::uint8_t>(0x80u) != 7) {
    return false;
  }
  if (metl::countr_zero<std::uint16_t>(0u) != 16 || metl::countr_zero<std::uint16_t>(0x0001u) != 0 ||
      metl::countr_zero<std::uint16_t>(0x8000u) != 15) {
    return false;
  }
  if (metl::countr_zero<std::uint32_t>(0u) != 32 || metl::countr_zero<std::uint32_t>(0x00000001u) != 0 ||
      metl::countr_zero<std::uint32_t>(0x80000000u) != 31) {
    return false;
  }
  if (metl::countr_zero<std::uint64_t>(0u) != 64 ||
      metl::countr_zero<std::uint64_t>(0x0000000000000001ull) != 0 ||
      metl::countr_zero<std::uint64_t>(0x8000000000000000ull) != 63) {
    return false;
  }

  return metl::countl_zero<std::uint32_t>(0u) == 32 && metl::countr_zero<std::uint32_t>(0u) == 32;
}

static_assert(static_checks(), "bit constexpr checks failed");

}  // namespace

int main() {
  CHECK_EQ(metl::popcount<std::uint64_t>(0xffff00000000000full), 20);

  CHECK_EQ(metl::bit_ceil<std::uint32_t>(1u), 1u);
  CHECK_EQ(metl::bit_floor<std::uint32_t>(1u), 1u);

  CHECK_EQ(metl::bit_floor<std::uint32_t>(0u), 0u);

  // Narrow types: the shift promotes to int, so a missing cast back was a
  // -Wconversion error in any consumer build that instantiated these.
  CHECK_EQ(metl::bit_floor(static_cast<std::uint8_t>(200u)), 128u);
  CHECK_EQ(metl::bit_floor(static_cast<std::uint16_t>(40000u)), 32768u);

  CHECK_EQ(metl::bit_ceil<std::uint32_t>(0u), 1u);

  CHECK_EQ(metl::bit_ceil<std::uint8_t>(129u), 0u);

  // Exercise the runtime (non-constant-evaluated) intrinsic dispatch: `volatile`
  // inputs prevent constant folding, so on MSVC the `_BitScan*` path is taken
  // and on GCC/Clang the builtins run at run time.
  volatile std::uint8_t v8 = 0x80u;
  volatile std::uint16_t v16 = 0x8000u;
  volatile std::uint32_t v32 = 0x80000000u;
  volatile std::uint64_t v64 = 0x8000000000000000ull;

  CHECK_EQ(metl::countl_zero<std::uint8_t>(v8), 0);
  CHECK_EQ(metl::countr_zero<std::uint8_t>(v8), 7);
  CHECK_EQ(metl::popcount<std::uint8_t>(v8), 1);
  CHECK_EQ(metl::countl_zero<std::uint16_t>(v16), 0);
  CHECK_EQ(metl::countr_zero<std::uint16_t>(v16), 15);
  CHECK_EQ(metl::popcount<std::uint16_t>(v16), 1);
  CHECK_EQ(metl::countl_zero<std::uint32_t>(v32), 0);
  CHECK_EQ(metl::countr_zero<std::uint32_t>(v32), 31);
  CHECK_EQ(metl::popcount<std::uint32_t>(v32), 1);
  CHECK_EQ(metl::countl_zero<std::uint64_t>(v64), 0);
  CHECK_EQ(metl::countr_zero<std::uint64_t>(v64), 63);
  CHECK_EQ(metl::popcount<std::uint64_t>(v64), 1);

  volatile std::uint32_t vzero = 0u;
  CHECK_EQ(metl::countl_zero<std::uint32_t>(vzero), 32);
  CHECK_EQ(metl::countr_zero<std::uint32_t>(vzero), 32);
  CHECK_EQ(metl::popcount<std::uint32_t>(vzero), 0);

  volatile std::uint32_t vall = 0xffffffffu;
  CHECK_EQ(metl::countl_zero<std::uint32_t>(vall), 0);
  CHECK_EQ(metl::countr_zero<std::uint32_t>(vall), 0);
  CHECK_EQ(metl::popcount<std::uint32_t>(vall), 32);

  // Zero through has_single_bit and bit_width at run time. The literal calls
  // above are folded by the compiler, and none of them passes these two a zero
  // outside a constant expression.
  CHECK(!metl::has_single_bit<std::uint32_t>(vzero));
  CHECK(metl::has_single_bit<std::uint32_t>(v32));
  CHECK(!metl::has_single_bit<std::uint32_t>(vall));
  CHECK_EQ(metl::bit_width<std::uint32_t>(vzero), 0);
  CHECK_EQ(metl::bit_width<std::uint32_t>(v32), 32);

  // Past the largest power of two the type holds, bit_ceil returns 0, as its
  // contract says, rather than shifting by the type's width (#770).
  volatile std::uint32_t over32 = 0x80000001u;
  volatile std::uint64_t over64 = 0x8000000000000001ull;
  CHECK_EQ(metl::bit_ceil<std::uint32_t>(over32), 0u);
  CHECK_EQ(metl::bit_ceil<std::uint64_t>(over64), 0u);
  volatile std::uint32_t top32 = 0x80000000u;
  CHECK_EQ(metl::bit_ceil<std::uint32_t>(top32), 0x80000000u);

  return metl_test::exit_code();
}
