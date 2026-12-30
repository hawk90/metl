// can_signals.cpp
//
// From a CAN receive interrupt to two decoded signals, with
//
//   - metl::spsc_queue: hands each frame from the interrupt to the main loop;
//   - metl::bitfield: takes a signal out of the two bytes that hold it.
//
// Receive two classic CAN data frames. The controller has checked the CRC and
// the driver supplies the standard ID, payload length and bytes. The interrupt
// only queues a copy. The main loop decodes these two synthetic DBC signals:
//
//   ID 0x181   SG_ Coolant : 12|10@1+ (0.1,-40)    degrees C
//   ID 0x281   SG_ Torque  : 12|10@0- (0.1,0)      Nm
//
// Same start bit and length, different bits on the wire. Bit 0 is the low
// bit of byte 0. Form just the two-byte window the signal occupies, without
// assuming anything about the CPU's byte order or the payload's alignment.

#include <array>
#include <cstdint>

#include <metl/bitfield.hpp>
#include <metl/spsc_queue.hpp>

namespace {

using payload = std::array<std::uint8_t, 8>;

struct frame {
  std::uint16_t id;
  std::uint8_t length;
  payload data;
};

using inbox = metl::spsc_queue<frame, 2>;

// One producer. A full queue drops the incoming frame and reports it to the driver.
bool on_receive(inbox& rx, const frame& message) noexcept {
  return rx.try_push(message);
}

constexpr int coolant_tenths(const payload& data) noexcept {
  // Intel: bit 12 is the LSB. Take bits 4..7 of byte 1, then 0..5 of byte 2.
  const auto word = static_cast<std::uint16_t>(data[1] | (static_cast<unsigned>(data[2]) << 8u));
  const auto raw = metl::bitfield<4, 10, std::uint16_t>::extract(word);
  return static_cast<int>(raw) - 400;
}

constexpr int torque_tenths(const payload& data) noexcept {
  // Motorola: bit 12 is the MSB. Take bits 4..0 of byte 1, jump to bit 7
  // of byte 2 and finish at bit 3. That leaves three low bits to discard.
  const auto word = static_cast<std::uint16_t>((static_cast<unsigned>(data[1]) << 8u) | data[2]);
  const auto raw = metl::bitfield<3, 10, std::uint16_t>::extract(word);
  // Signed 10-bit two's complement, without a signed right shift.
  return static_cast<int>(raw) - (raw >= 512 ? 1024 : 0);
}

struct readings {
  int coolant;
  int torque;
};

bool decode(const frame& message, readings& latest) noexcept {
  if (message.length < 3 || message.length > message.data.size()) {
    return false;
  }
  switch (message.id) {
    case 0x181:
      latest.coolant = coolant_tenths(message.data);
      return true;
    case 0x281:
      latest.torque = torque_tenths(message.data);
      return true;
    default:
      return false;
  }
}

}  // namespace

int main() {
  // Drive the two roles in sequence so the example also runs on a host.
  constexpr payload bytes{0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0};
  inbox rx;
  if (!on_receive(rx, {0x181, 8, bytes}) || !on_receive(rx, {0x281, 8, bytes})) {
    return 1;
  }
  if (on_receive(rx, {0x181, 8, {}})) {
    return 2;  // Full: neither queued frame should be overwritten.
  }

  readings latest{};
  frame next{};
  if (!rx.try_pop(next) || !decode(next, latest) || latest.coolant != 0x163 - 400) {
    return 3;
  }
  if (!rx.try_pop(next) || !decode(next, latest) || latest.torque != 0x28A - 1024) {
    return 4;
  }
  if (!rx.empty() || decode({0x181, 2, bytes}, latest) || decode({0x381, 8, bytes}, latest)) {
    return 5;
  }
  // Positive limit and most negative value exercise both sides of the sign bit.
  static_assert(torque_tenths({0, 0x0F, 0xF8}) == 511);
  static_assert(torque_tenths({0, 0x10, 0}) == -512);
  return 0;
}
