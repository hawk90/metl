#pragma once

// The board that the scenarios in this directory run on: three interrupts of
// different priority, which a scenario raises itself, and on the target timers that
// raise them at moments nobody chose.
//
// On an ARMv7-M target under QEMU (the mps2 boards of tools/target/run_qemu_tests.py)
// these are real interrupts. Elsewhere raise() calls the handler when a core would:
// at once, or after the handler of the same or a higher priority has returned. So
// a scenario runs on a host as well, under the sanitizers and with a debugger.
// board::lock masks them; on the target it is metl::irq_lock.

#include <cstddef>
#include <cstdint>

#include <metl/lock.hpp>

#if METL_HAS_IRQ_MASKING && !defined(__ARM_ARCH_6M__)
#define METL_SCENARIO_REAL_INTERRUPTS 1
#else
#define METL_SCENARIO_REAL_INTERRUPTS 0
#endif

namespace board {

constexpr unsigned interrupt_count = 3;  // 0 is the most urgent
using handler_type = void (*)();

#if METL_SCENARIO_REAL_INTERRUPTS

inline volatile std::uint32_t& reg(std::uintptr_t address) noexcept {
  return *reinterpret_cast<volatile std::uint32_t*>(address);
}

// The CMSDK timers of the mps2 boards. The third is the SP804-like dual timer.
constexpr std::uintptr_t timers[interrupt_count] = {0x40000000u, 0x40001000u, 0x40002000u};
constexpr unsigned first_irq = 8;

inline handler_type handlers[interrupt_count];

template <unsigned N>
void entry() {
  reg(timers[N] + 12) = 1;  // INTCLEAR, at the same place in both kinds
  __asm__ __volatile__("dsb" ::: "memory");
  handlers[N]();
}

inline void raise(unsigned interrupt) noexcept {
  reg(0xE000E200u) = 1u << (first_irq + interrupt);
  __asm__ __volatile__("dsb\n\tisb" ::: "memory");
}

// `timed` has a bit for each interrupt that a timer raises as well. An interrupt that
// means something, such as a button, has none.
inline void start(const handler_type (&to)[interrupt_count], unsigned timed) noexcept {
  constexpr std::size_t vector_count = 16 + 32;
  alignas(256) static std::uint32_t vectors[vector_count];
  const auto* existing =
      reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(reg(0xE000ED08u)));
  for (std::size_t i = 0; i < 16; ++i) {
    vectors[i] = existing[i];
  }
  constexpr handler_type entries[interrupt_count] = {&entry<0>, &entry<1>, &entry<2>};
  std::uint32_t priorities = 0;
  for (unsigned i = 0; i < interrupt_count; ++i) {
    handlers[i] = to[i];
    vectors[16 + first_irq + i] =
        static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(entries[i])) | 1u;
    priorities |= (0x40u * (i + 1)) << (8 * i);
  }
  reg(0xE000ED08u) = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&vectors[0]));
  reg(0xE000E400u + first_irq) = priorities;
  __asm__ __volatile__("dsb\n\tisb" ::: "memory");
  reg(0xE000E100u) = 7u << first_irq;

  // About 97, 131 and 211 us at 25 MHz: they drift through each other.
  if ((timed & 1u) != 0) {
    reg(timers[0] + 8) = reg(timers[0] + 4) = 2437;
    reg(timers[0]) = 0x9;
  }
  if ((timed & 2u) != 0) {
    reg(timers[1] + 8) = reg(timers[1] + 4) = 3271;
    reg(timers[1]) = 0x9;
  }
  if ((timed & 4u) != 0) {
    reg(timers[2]) = 5273;
    reg(timers[2] + 8) = 0xE2;
  }
  __asm__ __volatile__("cpsie i" ::: "memory");
}

using lock = metl::irq_lock;

inline void stop() noexcept {
  reg(0xE000E180u) = 7u << first_irq;
  __asm__ __volatile__("dsb\n\tisb" ::: "memory");
}

#else

namespace detail {
inline handler_type handlers[interrupt_count];
inline bool pending[interrupt_count];
inline unsigned running = interrupt_count;  // the priority of the active handler
inline bool masked = false;

inline void run_pending() {
  for (unsigned i = 0; !masked && i < running; ++i) {
    if (pending[i]) {
      pending[i] = false;
      const unsigned interrupted = running;
      running = i;
      handlers[i]();
      running = interrupted;
      i = static_cast<unsigned>(-1);  // it may have raised a more urgent one
    }
  }
}
}  // namespace detail

inline void raise(unsigned interrupt) {
  detail::pending[interrupt] = true;
  detail::run_pending();
}

// What metl::irq_lock does on the target, for the interrupts that raise() makes.
struct host_lock {
  using state_type = bool;

  METL_NODISCARD static state_type lock() noexcept {
    const bool before = detail::masked;
    detail::masked = true;
    return before;
  }
  static void unlock(state_type before) {
    detail::masked = before;
    detail::run_pending();
  }
};
using lock = host_lock;

inline void start(const handler_type (&to)[interrupt_count], unsigned /*timed*/) noexcept {
  for (unsigned i = 0; i < interrupt_count; ++i) {
    detail::handlers[i] = to[i];
  }
}

inline void stop() noexcept {}

#endif

}  // namespace board

// Random numbers from a seed that the scenario prints, so that a failure can be
// played again: compile with -DMETL_SCENARIO_SEED=<n>.
#ifndef METL_SCENARIO_SEED
#define METL_SCENARIO_SEED 1
#endif

class dice {
 public:
  explicit dice(std::uint32_t seed) noexcept : state_(seed * 2654435761u + 0x9E3779B9u) {}

  std::uint32_t next() noexcept {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return state_;
  }
  std::uint32_t below(std::uint32_t limit) noexcept { return next() % limit; }
  bool percent(std::uint32_t chance) noexcept { return below(100) < chance; }

 private:
  std::uint32_t state_;
};
