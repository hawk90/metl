#pragma once

// The flash of a microcontroller, for the scenarios in this directory: a unit of eight
// bytes is written at once and only once after an erase, and the power can fail in the
// middle of a write or an erase.

#include "board.hpp"
#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

template <std::size_t Sectors, std::size_t SectorSize>
class flash_model {
 public:
  static constexpr std::size_t unit_size = 8;
  using unit = std::array<std::uint8_t, unit_size>;

  std::array<std::uint8_t, Sectors * SectorSize> bytes{};
  bool powered = true;
  bool unlocked = false;
  std::uint32_t steps = 0;
  std::uint32_t fail_at = 0;          // the power fails in this step; 0 for never
  std::size_t worn_sector = Sectors;  // this one keeps a bit at zero after an erase

  std::uint32_t weak_one_in = 300;  // now and then a write does not take

  // `pass_time` is called with the milliseconds that a step takes.
  flash_model(dice& random, void (*pass_time)(std::uint32_t)) : dice_(random), pass_time_(pass_time) {
    bytes.fill(0xFF);
  }

  void program(std::size_t address, const unit& data) {
    if (!begin()) {
      return;
    }
    CHECK_EQ(address % unit_size, 0u);
    const bool weak = dice_.below(weak_one_in) == 0;
    for (std::size_t i = 0; i < unit_size; ++i) {
      std::uint8_t& cell = bytes[address + i];
      CHECK_EQ(cell, 0xFF);  // it was erased, and not written since
      auto cleared = static_cast<std::uint8_t>(~data[i]);
      if (!powered || (weak && i == 3)) {
        cleared = static_cast<std::uint8_t>(cleared & dice_.next());
      }
      cell = static_cast<std::uint8_t>(cell & ~cleared);
    }
    pass_time_(dice_.below(2));
  }

  void erase(std::size_t sector) {
    if (!begin()) {
      return;
    }
    for (std::size_t i = 0; i < SectorSize; ++i) {
      std::uint8_t& cell = bytes[sector * SectorSize + i];
      cell = static_cast<std::uint8_t>(powered ? 0xFF : cell | (dice_.next() & dice_.next()));
    }
    if (sector == worn_sector) {
      std::uint8_t& cell = bytes[sector * SectorSize + 333];
      cell = static_cast<std::uint8_t>(cell & 0xF7);
    }
    pass_time_(20);
  }

 private:
  bool begin() {
    CHECK(unlocked);
    if (!powered) {
      return false;
    }
    powered = ++steps != fail_at;
    return true;
  }

  dice& dice_;
  void (*pass_time_)(std::uint32_t);
};
