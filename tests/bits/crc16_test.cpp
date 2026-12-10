#include <cstddef>
#include <cstdint>

#include <metl/crc16.hpp>

namespace {

constexpr bool constexpr_checks() {
  constexpr char text[] = "123456789";
  return metl::crc16(text) == 0x29B1u;
}

static_assert(constexpr_checks(), "crc16 constexpr checks failed");

}  // namespace

int main() {
  constexpr std::uint8_t payload[] = {0x01u, 0x02u, 0x03u, 0x04u};
  const auto payload_crc = metl::crc16(payload, sizeof(payload));
  if (payload_crc != 0x89C3u) {
    return 1;
  }

  constexpr std::uint8_t bytes[] = {'M', 'E', 'T', 'L'};
  const auto span_crc = metl::crc16(metl::span<const std::uint8_t>(bytes, sizeof(bytes)));
  if (span_crc != 0x6EB4u) {
    return 2;
  }

  const auto raw_crc = metl::crc16("123456789");
  if (raw_crc != 0x29B1u) {
    return 3;
  }

  const auto seeded_crc = metl::crc16("123456789", metl::crc16_params{0u, 0u});
  if (seeded_crc != 0x31C3u) {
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
  if (metl::crc16(received) != 0x29B1u) {
    return 5;
  }

  // Chaining: the rule stated on crc16_params, at every split of the message
  // (both empty parts included) and for a final_xor of zero and of non-zero.
  const std::uint8_t message[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  const metl::crc16_params all_params[] = {
      metl::crc16_params{}, metl::crc16_params{0x5Au, 0x00u}, metl::crc16_params{0x5Au, 0xA5u}};
  for (const metl::crc16_params& params : all_params) {
    const auto whole = metl::crc16(message, sizeof(message), params);
    for (std::size_t split = 0; split <= sizeof(message); ++split) {
      const auto first = metl::crc16(message, split, params);
      const metl::crc16_params next{static_cast<std::uint16_t>(first ^ params.final_xor), params.final_xor};
      if (metl::crc16(message + split, sizeof(message) - split, next) != whole) {
        return 90;
      }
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
  if (metl::crc16(unterminated.digits) != metl::crc16("123456789")) {
    return 6;
  }

  return 0;
}
