#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include <metl/crc32.hpp>

namespace {

constexpr bool constexpr_checks() {
  constexpr char text[] = "123456789";
  return metl::crc32(text) == 0xCBF43926u && metl::crc32("123456789", 9) == 0xCBF43926u;
}

static_assert(constexpr_checks(), "crc32 constexpr checks failed");
// A catalogue variant that differs from the default only in its final XOR, with
// the catalogue's check value.
static_assert(metl::crc32("123456789", metl::crc32_params{0xFFFFFFFFu, 0x00000000u}) == 0x340BC6D9u,
              "CRC-32/JAMCRC");
static_assert(metl::crc32("123456789", 9, metl::crc32_params{0xFFFFFFFFu, 0x00000000u}) == 0x340BC6D9u,
              "CRC-32/JAMCRC, by length");

// Which arguments the one-argument form takes: a char array, and not a
// volatile one, which it cannot read as plain char.
template <typename T, typename = void>
struct takes_text : std::false_type {};
template <typename T>
struct takes_text<T, std::void_t<decltype(metl::crc32(std::declval<T&>()))>> : std::true_type {};
static_assert(takes_text<const char[4]>::value && takes_text<char[4]>::value, "a char array is text");
static_assert(!takes_text<volatile char[4]>::value, "a volatile char array is not taken");

}  // namespace

int main() {
  constexpr std::uint8_t payload[] = {0x01u, 0x02u, 0x03u, 0x04u};
  const auto payload_crc = metl::crc32(payload, sizeof(payload));
  if (payload_crc != 0xB63CFBCD) {
    return 1;
  }

  constexpr std::uint8_t bytes[] = {'M', 'E', 'T', 'L'};
  const auto span_crc = metl::crc32(metl::span<const std::uint8_t>(bytes, sizeof(bytes)));
  if (span_crc != 0x9FD6853Cu) {
    return 2;
  }

  const auto raw_crc = metl::crc32("123456789");
  if (raw_crc != 0xCBF43926u) {
    return 3;
  }

  const auto seeded_crc = metl::crc32("123456789", metl::crc32_params{0u, 0u});
  if (seeded_crc != 0x2DFD2D88u) {
    return 4;
  }

  // The same string in a buffer filled at run time, as a received one would
  // be. The literal calls above initialize const locals, which the compiler
  // evaluates as constants, so only this runs the NUL scan and the C-string
  // fold at run time.
  char received[10] = {};
  for (std::size_t i = 0; i < 9; ++i) {
    received[i] = static_cast<char>('1' + i);
  }
  if (metl::crc32(received) != 0xCBF43926u) {
    return 5;
  }

  // Chaining: the rule stated on crc32_params, at every split of the message
  // (both empty parts included) and for a final_xor of zero and of non-zero.
  const std::uint8_t message[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  const metl::crc32_params all_params[] = {
      metl::crc32_params{}, metl::crc32_params{0x5Au, 0x00u}, metl::crc32_params{0x5Au, 0xA5u}};
  for (const metl::crc32_params& params : all_params) {
    const auto whole = metl::crc32(message, sizeof(message), params);
    for (std::size_t split = 0; split <= sizeof(message); ++split) {
      const auto first = metl::crc32(message, split, params);
      const metl::crc32_params next{static_cast<std::uint32_t>(first ^ params.final_xor), params.final_xor};
      if (metl::crc32(message + split, sizeof(message) - split, next) != whole) {
        return 90;
      }
    }
  }

  // An unterminated array is checksummed up to its end, never past it (#167).
  // It is followed by a known byte, so a read past the end changes the result
  // even without ASan. Filled at run time, as `received` is, so the scan stops
  // at the extent at run time and not only in a constant evaluation.
  struct frame {
    char digits[9];
    char after;
  };
  frame unterminated{};
  for (std::size_t i = 0; i < 9; ++i) {
    unterminated.digits[i] = static_cast<char>('1' + i);
  }
  unterminated.after = 'x';
  if (metl::crc32(unterminated.digits) != metl::crc32("123456789")) {
    return 6;
  }

  // A char* with its length. nullptr with 0 is still the empty const void*
  // buffer, not an ambiguous call.
  char mutable_text[] = "123456789";
  char* text_pointer = mutable_text;
  if (metl::crc32(text_pointer, 9) != metl::crc32("123456789")) {
    return 7;
  }
  if (metl::crc32(nullptr, 0) != metl::crc32(static_cast<const void*>(mutable_text), 0)) {
    return 8;
  }

  // Text, not a buffer: an array stops at a NUL inside it, the length form
  // does not.
  const char with_nul[4] = {'a', '\0', 'b', 'c'};
  if (metl::crc32(with_nul) != metl::crc32("a") ||
      metl::crc32(with_nul, sizeof(with_nul)) == metl::crc32("a")) {
    return 9;
  }

  return 0;
}
