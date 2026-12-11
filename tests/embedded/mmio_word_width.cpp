// Target half of the mmio word-width contract: on a 32-bit core, a register
// access wider than a machine word is refused.
//
// The host compile_fail cases (tests/compile_fail/*_wider_than_word.cpp) need
// an unsigned __int128 there, because a 64-bit host's word is 8 bytes and a
// std::uint64_t is one access. That proves the assertion fires, but not that
// it fires for std::uint64_t, which is the type that is two bus accesses
// (ldrd on Cortex-M4; two ldr on Cortex-M0) on the cores METL targets.
//
// CI compiles this for each Cortex-M core:
//
//   no METL_MMIO_WIDE_FORM      word-sized accesses must compile (the control)
//   METL_MMIO_WIDE_FORM=1..4    each form with std::uint64_t must NOT compile,
//                               and must fail on its own assertion
//
// Compiled freestanding, never linked or run.

#include <cstdint>

#include <metl/mmio.hpp>
#include <metl/register_access.hpp>

static_assert(sizeof(std::uintptr_t) == 4, "this probe is for a 32-bit core");

extern "C" std::uint32_t metl_mmio_word_width_anchor(volatile std::uint32_t* reg) noexcept;
extern "C" std::uint32_t metl_mmio_word_width_anchor(volatile std::uint32_t* reg) noexcept {
  metl::write_once(reg, metl::read_once(reg) + 1u);
  metl::mmio_ptr<std::uint32_t> ptr(reg);
  return ptr.read();
}

#if defined(METL_MMIO_WIDE_FORM)
extern "C" void metl_mmio_word_width_offender(volatile std::uint64_t* reg) noexcept;
extern "C" void metl_mmio_word_width_offender(volatile std::uint64_t* reg) noexcept {
#if METL_MMIO_WIDE_FORM == 1
  metl::mmio_ptr<std::uint64_t> ptr(reg);
  (void)ptr.read();
#elif METL_MMIO_WIDE_FORM == 2
  using wide = metl::mmio_register<std::uint64_t, 0x40000000u>;
  (void)wide::read();
  (void)reg;
#elif METL_MMIO_WIDE_FORM == 3
  (void)metl::read_once(reg);
#elif METL_MMIO_WIDE_FORM == 4
  metl::write_once(reg, std::uint64_t{1});
#else
#error "METL_MMIO_WIDE_FORM must be 1 to 4"
#endif
}
#endif
