#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include <metl/crc8.hpp>

namespace {

constexpr bool constexpr_checks() {
  constexpr char text[] = "123456789";
  return metl::crc8(text) == 0xF4u && metl::crc8("123456789", 9) == 0xF4u;
}

static_assert(constexpr_checks(), "crc8 constexpr checks failed");
// A catalogue variant that differs from the default only in its final XOR, with
// the catalogue's check value.
static_assert(metl::crc8("123456789", metl::crc8_params{0x00u, 0x55u}) == 0xA1u, "CRC-8/I-432-1");
static_assert(metl::crc8("123456789", 9, metl::crc8_params{0x00u, 0x55u}) == 0xA1u,
              "CRC-8/I-432-1, by length");

// Which arguments the one-argument form takes: a char array, and not a
// volatile one, which it cannot read as plain char.
template <typename T, typename = void>
struct takes_text : std::false_type {};
template <typename T>
struct takes_text<T, std::void_t<decltype(metl::crc8(std::declval<T&>()))>> : std::true_type {};
static_assert(takes_text<const char[4]>::value && takes_text<char[4]>::value, "a char array is text");
static_assert(!takes_text<volatile char[4]>::value, "a volatile char array is not taken");

}  // namespace

int main() {
  constexpr std::uint8_t payload[] = {0x01u, 0x02u, 0x03u, 0x04u};
  const auto payload_crc = metl::crc8(payload, sizeof(payload));
  CHECK_EQ(payload_crc, 0xE3u);

  constexpr std::uint8_t bytes[] = {'M', 'E', 'T', 'L'};
  const auto span_crc = metl::crc8(metl::span<const std::uint8_t>(bytes, sizeof(bytes)));
  CHECK_EQ(span_crc, 0x98u);

  const auto raw_crc = metl::crc8("123456789");
  CHECK_EQ(raw_crc, 0xF4u);

  const auto seeded_crc = metl::crc8("123456789", metl::crc8_params{0xFFu, 0x00u});
  CHECK_EQ(seeded_crc, 0xFBu);

  // The same string in a buffer filled at run time, as a received one would
  // be. The literal calls above initialize const locals, which the compiler
  // evaluates as constants, so only this runs the NUL scan and the C-string
  // fold at run time.
  char received[10] = {};
  for (std::size_t i = 0; i < 9; ++i) {
    received[i] = static_cast<char>('1' + i);
  }
  CHECK_EQ(metl::crc8(received), 0xF4u);

  // Chaining: the rule stated on crc8_params, at every split of the message
  // (both empty parts included) and for a final_xor of zero and of non-zero.
  const std::uint8_t message[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  const metl::crc8_params all_params[] = {
      metl::crc8_params{}, metl::crc8_params{0x5Au, 0x00u}, metl::crc8_params{0x5Au, 0xA5u}};
  for (const metl::crc8_params& params : all_params) {
    const auto whole = metl::crc8(message, sizeof(message), params);
    for (std::size_t split = 0; split <= sizeof(message); ++split) {
      const auto first = metl::crc8(message, split, params);
      const metl::crc8_params next{static_cast<std::uint8_t>(first ^ params.final_xor), params.final_xor};
      CHECK_EQ(metl::crc8(message + split, sizeof(message) - split, next), whole);
    }
  }

  // An unterminated array is checksummed up to its end, never past it (#167).
  // It is followed by a known byte, so a read past the end changes the result
  // even without ASan.
  struct frame {
    char digits[9];
    char after;
  };
  const frame unterminated = {{'1', '2', '3', '4', '5', '6', '7', '8', '9'}, 'x'};
  CHECK_EQ(metl::crc8(unterminated.digits), metl::crc8("123456789"));

  // A char* with its length. nullptr with 0 is still the empty const void*
  // buffer, not an ambiguous call.
  char mutable_text[] = "123456789";
  char* text_pointer = mutable_text;
  CHECK_EQ(metl::crc8(text_pointer, 9), metl::crc8("123456789"));
  CHECK_EQ(metl::crc8(nullptr, 0), metl::crc8(static_cast<const void*>(mutable_text), 0));

  // Text, not a buffer: an array stops at a NUL inside it, the length form
  // does not.
  const char with_nul[4] = {'a', '\0', 'b', 'c'};
  CHECK_EQ(metl::crc8(with_nul), metl::crc8("a"));
  CHECK(!(metl::crc8(with_nul, sizeof(with_nul)) == metl::crc8("a")));

  return metl_test::exit_code();
}
