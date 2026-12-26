// command_dispatch.cpp
//
// Answering binary commands from a host, with
//
//   - metl::lookup_table — opcode to handler, built at compile time;
//   - metl::crc32        — is the frame intact?
//   - metl::endian       — the byte order of the wire, on any CPU;
//   - metl::expected     — an answer or the reason there is none.
//
// The frame, every number big-endian:
//
//     | opcode (1) | argument (4) | CRC-32 of the first 5 bytes (4) |
//
// The table is constexpr, so it needs no start-up code and the linker can keep
// it in flash. Adding a command is one line, and a static_assert below refuses
// the build if two commands share an opcode: lookup_table itself does not check,
// and would always find the first.
//
// Numbers are copied out of the frame with memcpy rather than read through a
// std::uint32_t*. The argument starts at offset 1, and an unaligned load faults
// on a Cortex-M0.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <metl/crc32.hpp>
#include <metl/endian.hpp>
#include <metl/expected.hpp>
#include <metl/lookup_table.hpp>
#include <metl/span.hpp>

namespace {

enum class command_error : std::uint8_t { bad_length, bad_crc, unknown_opcode, bad_argument };

using reply = metl::expected<std::uint32_t, command_error>;
using handler = reply (*)(std::uint32_t argument);

std::uint32_t g_led_mask = 0;

reply ping(std::uint32_t argument) {
  return argument;
}

reply set_leds(std::uint32_t argument) {
  if (argument > 0x0Fu) {  // four LEDs
    return metl::unexpected<command_error>(command_error::bad_argument);
  }
  g_led_mask = argument;
  return g_led_mask;
}

reply get_leds(std::uint32_t) {
  return g_led_mask;
}

using entry = metl::lookup_entry<std::uint8_t, handler>;
constexpr auto kCommands = metl::make_lookup_table(std::array<entry, 3>{{
    {0x01, &ping},
    {0x10, &set_leds},
    {0x11, &get_leds},
}});

template <typename Table>
constexpr bool keys_are_unique(const Table& table) {
  for (std::size_t i = 0; i < table.size(); ++i) {
    for (std::size_t j = i + 1; j < table.size(); ++j) {
      if (table.nth(i).key == table.nth(j).key) {
        return false;
      }
    }
  }
  return true;
}
static_assert(keys_are_unique(kCommands), "two commands share an opcode");

constexpr std::size_t kBodySize = 5;
constexpr std::size_t kFrameSize = kBodySize + 4;
using frame = std::array<std::uint8_t, kFrameSize>;

std::uint32_t load_be32(const std::uint8_t* from) {
  std::uint32_t wire = 0;
  std::memcpy(&wire, from, sizeof wire);
  return metl::from_big_endian(wire);
}

void store_be32(std::uint8_t* to, std::uint32_t value) {
  const std::uint32_t wire = metl::to_big_endian(value);
  std::memcpy(to, &wire, sizeof wire);
}

// The device side: checks the frame before it looks at a single field.
reply handle(metl::span<const std::uint8_t> bytes) {
  if (bytes.size() != kFrameSize) {
    return metl::unexpected<command_error>(command_error::bad_length);
  }
  if (metl::crc32(bytes.first(kBodySize)) != load_be32(bytes.data() + kBodySize)) {
    return metl::unexpected<command_error>(command_error::bad_crc);
  }
  const handler* found = kCommands.find_value(bytes[0]);
  if (found == nullptr) {
    return metl::unexpected<command_error>(command_error::unknown_opcode);
  }
  return (*found)(load_be32(bytes.data() + 1));
}

// The host side.
frame make_frame(std::uint8_t opcode, std::uint32_t argument) {
  frame f{};
  f[0] = opcode;
  store_be32(f.data() + 1, argument);
  store_be32(f.data() + kBodySize, metl::crc32(metl::span<const std::uint8_t>(f.data(), kBodySize)));
  return f;
}

bool fails_with(const reply& r, command_error e) {
  return !r && r.error() == e;
}

}  // namespace

int main() {
  // The byte order is the wire's, whatever this CPU uses.
  const frame ping_frame = make_frame(0x01, 0x11223344u);
  if (ping_frame[1] != 0x11 || ping_frame[4] != 0x44) {
    return 1;
  }
  const reply pong = handle(ping_frame);
  if (!pong || *pong != 0x11223344u) {
    return 2;
  }

  // A command changes state, and the next one reads it back.
  if (!handle(make_frame(0x10, 0x05))) {
    return 3;
  }
  const reply leds = handle(make_frame(0x11, 0));
  if (!leds || *leds != 0x05) {
    return 4;
  }

  // One flipped bit is caught, and the command does not run.
  frame damaged = make_frame(0x10, 0x0F);
  damaged[4] ^= 0x08;
  if (!fails_with(handle(damaged), command_error::bad_crc) || g_led_mask != 0x05) {
    return 5;
  }

  // So are a short frame, an opcode nobody registered and a value out of range.
  if (!fails_with(handle(metl::span<const std::uint8_t>(ping_frame.data(), 3)), command_error::bad_length)) {
    return 6;
  }
  if (!fails_with(handle(make_frame(0x7F, 0)), command_error::unknown_opcode)) {
    return 7;
  }
  if (!fails_with(handle(make_frame(0x10, 0x10)), command_error::bad_argument) || g_led_mask != 0x05) {
    return 8;
  }

  std::printf("command_dispatch: %u commands, LEDs 0x%X\n",
              static_cast<unsigned>(kCommands.size()),
              static_cast<unsigned>(g_led_mask));
  return 0;
}
