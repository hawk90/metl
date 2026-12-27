#pragma once

// set_vector(n, handler): installs the handler of exception `n` on a Cortex-M target,
// for the tests that need a real interrupt. External interrupt i is exception 16 + i.
//
// Since ARMv7-M the vector table can move (VTOR), so this copies it to RAM and changes
// the copy. That is architectural; the names the C runtime gives its handlers are not.
//
// ARMv6-M has no VTOR. There qemu_runner_shim.cpp links a table whose every entry jumps
// through metl_test_vectors, and this writes to that.
//
// Empty on a host, where the tests that include it report a skip.

#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')

#include <cstddef>
#include <cstdint>

namespace metl_test {

constexpr std::size_t vector_count = 16 + 32;

inline volatile std::uint32_t& core_register(std::uintptr_t address) noexcept {
  return *reinterpret_cast<volatile std::uint32_t*>(address);
}

// True on a core that has VTOR. An ARMv6-M build may run on one of those too.
inline bool runs_on_armv7m() noexcept {
  return (core_register(0xE000ED00u) >> 16 & 0xFu) == 0xFu;  // CPUID, architecture
}

}  // namespace metl_test

#if defined(__ARM_ARCH_6M__)

extern "C" void (*volatile metl_test_vectors[metl_test::vector_count])();

namespace metl_test {
inline void set_vector(std::size_t n, void (*handler)()) noexcept {
  metl_test_vectors[n] = handler;
}
}  // namespace metl_test

#else

namespace metl_test {
inline void set_vector(std::size_t n, void (*handler)()) noexcept {
  // Aligned to a power of two no smaller than the table.
  alignas(256) static std::uint32_t table[vector_count];
  volatile std::uint32_t& vtor = core_register(0xE000ED08u);
  const auto own = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&table[0]));
  if (vtor != own) {
    const auto* existing = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vtor));
    for (std::size_t i = 0; i < 16; ++i) {
      table[i] = existing[i];
    }
  }
  // Without the Thumb bit the core faults on entry.
  table[n] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(handler)) | 1u;
  vtor = own;
  __asm__ __volatile__("dsb\n\tisb" ::: "memory");
}
}  // namespace metl_test

#endif  // __ARM_ARCH_6M__

#endif  // Cortex-M
