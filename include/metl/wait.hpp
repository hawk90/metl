#pragma once

#include "metl/compiler.hpp"
#include "metl/detail/abi.hpp"

#include <atomic>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

// Whether the target has the ARM hint instructions YIELD, SEV and WFE. They
// arrived with ARMv6K and ARMv6T2 (and are in ARMv6-M and every later
// profile); an ARM7TDMI, ARM9 or non-K ARM11 does not assemble them. On those
// cores the three functions below fall back to a compiler barrier, as on any
// other target without the instructions. (GCC has spelled ARMv6KZ both
// __ARM_ARCH_6KZ__ and __ARM_ARCH_6ZK__.) On ARMv6K the hints exist in ARM
// state only; their Thumb encodings arrived with ARMv6T2 and ARMv6-M, so an
// ARM1176 compiling Thumb-1 code takes the fallback too (#316). The arm-hints CI job assembles this
// header per architecture and checks where the hints appear.
#ifdef __aarch64__
#define METL_DETAIL_ARM_HINTS 1
#elif defined(__arm__) && defined(__ARM_ARCH) &&                                              \
    (__ARM_ARCH >= 7 || defined(__ARM_ARCH_6T2__) || defined(__ARM_ARCH_6M__) ||              \
     ((defined(__ARM_ARCH_6K__) || defined(__ARM_ARCH_6KZ__) || defined(__ARM_ARCH_6ZK__)) && \
      (!defined(__thumb__) || defined(__thumb2__))))
#define METL_DETAIL_ARM_HINTS 1
#else
#define METL_DETAIL_ARM_HINTS 0
#endif

// The DSB in front of SEV: an instruction since ARMv7 and in ARMv6-M, a CP15
// operation on the ARMv6 cores that have the hints.
#if METL_DETAIL_ARM_HINTS
#if defined(__aarch64__) || __ARM_ARCH >= 7 || defined(__ARM_ARCH_6M__)
#define METL_DETAIL_DSB_SEV() __asm__ __volatile__("dsb sy\n\tsev" ::: "memory")
#else
#define METL_DETAIL_DSB_SEV() __asm__ __volatile__("mcr p15, 0, %0, c7, c10, 4\n\tsev" ::"r"(0) : "memory")
#endif
#endif

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @file
/// @brief Primitives for waiting: spin hints and the event-based idle idiom.
///
/// These are **two different things** and METL keeps them apart on purpose.
///
/// `cpu_relax()` is a *hint inside a spin loop*. It tells the core that this
/// iteration is a poll, so it can de-pipeline, yield an SMT sibling, or back off
/// the memory system. It never sleeps, and it never lowers power meaningfully.
///
/// `wait_for_event()` **stops the core** until an event arrives. On ARM that is
/// the `WFE`/`SEV` pair, and it is the real idle idiom on a microcontroller: a
/// Cortex-M spinning on `cpu_relax()` burns the same current as a busy loop,
/// because the `YIELD` instruction ARMv7-M defines as a spin hint is
/// architecturally permitted to be — and in practice is — a `NOP`.
///
/// Giving both behaviours one name would be a lie on every target: a "relax"
/// that sleeps is wrong for a low-latency spin, and a "relax" that burns power
/// is wrong for a battery-powered MCU. The caller has to choose, so the API
/// makes them.

/// @brief Spin-loop hint: this iteration is a poll, not work.
///
/// Lowers to `PAUSE` on x86, `YIELD` on ARM (ARMv6K/v6T2/v6-M and later),
/// `PAUSE` (Zihintpause) on RISC-V where available, and a compiler barrier
/// elsewhere. Never sleeps and never blocks; the loop keeps running at full
/// speed.
///
/// With GCC and Clang it is also a compiler barrier, so a loop around a plain
/// load reads it again each time. Read the flag through an atomic or `volatile`
/// anyway: that is what makes it safe to share.
///
/// Progress guarantee: wait-free, bounded — a single instruction or nothing.
/// Safe in ISR context.
///
/// @warning On Cortex-M this is effectively a `NOP` and saves no power. Use
///          `wait_for_event()` when the goal is to idle rather than to poll.
METL_FORCE_INLINE void cpu_relax() noexcept {
#if defined(_MSC_VER)
#if defined(_M_IX86) || defined(_M_X64)
  _mm_pause();
#elif defined(_M_ARM) || defined(_M_ARM64)
  __yield();
#else
  std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
#elif defined(__i386__) || defined(__x86_64__)
  __asm__ __volatile__("pause" ::: "memory");
#elif METL_DETAIL_ARM_HINTS
  // YIELD is a hint in both A-profile and M-profile. On Cortex-M it is a NOP in
  // practice — see the warning above.
  __asm__ __volatile__("yield" ::: "memory");
#elif defined(__riscv) && defined(__riscv_zihintpause)
  __asm__ __volatile__("pause" ::: "memory");
#else
  // No relax instruction on this target: keep the compiler barrier so the spin
  // loop still reloads its condition.
  std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
}

/// @brief Sets the event register of every core, waking those in `wait_for_event()`.
///
/// Lowers to `DSB` and `SEV` on ARM. `SEV` is not a memory access, so nothing
/// else orders it: without the `DSB` another core could wake before the flag you
/// stored is visible, read the old value and wait again, for good (#837). So
/// store the flag first, then call this. On targets with no event mechanism this
/// is a no-op (with a compiler barrier), which is correct because
/// `wait_for_event()` there degrades to a spin hint and needs no wakeup.
///
/// Progress guarantee: wait-free, bounded: the `DSB` waits for the writes already
/// issued to complete. Safe in ISR context — signalling from an ISR is the
/// intended use.
METL_FORCE_INLINE void send_event() noexcept {
#if defined(_MSC_VER)
#if defined(_M_ARM) || defined(_M_ARM64)
#if defined(_M_ARM64)
  __dsb(_ARM64_BARRIER_SY);
#else
  __dsb(_ARM_BARRIER_SY);
#endif
  __sev();
#else
  std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
#elif METL_DETAIL_ARM_HINTS
  METL_DETAIL_DSB_SEV();
#else
  std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
}

/// @brief Stops the core until an event arrives (ARM `WFE`).
///
/// The low-power counterpart to `cpu_relax()`. On ARM the core halts until the
/// event register is set: by an interrupt that is taken, or by a `SEV` on this or
/// another core. On targets with no such mechanism -- including ARM cores before
/// ARMv6K -- this degrades to `cpu_relax()`, so a loop written against this API
/// stays correct everywhere; only the power behaviour differs.
///
/// **Always call this in a loop that re-checks the condition.** `WFE` may return
/// spuriously, and the event register is sticky: an event that arrives before
/// the `WFE` makes it return immediately rather than being lost. The re-check is
/// what makes both cases safe:
///
/// @code
/// while (!ready()) {
///   metl::wait_for_event();   // ISR sets `ready` and calls metl::send_event()
/// }
/// @endcode
///
/// Progress guarantee: **blocking, bounded only if a wakeup is guaranteed.** The
/// caller owns that guarantee — an interrupt that never fires, or a `send_event()`
/// that never happens, leaves the core halted indefinitely.
///
/// @warning On Cortex-M an interrupt that PRIMASK masks does not wake the core,
///          unless `SCR.SEVONPEND` is set. Do not call this while holding an
///          `irq_lock`.
/// @warning Do not use inside an ISR to wait for the main loop or for an interrupt
///          of the same or a lower priority on the same core: neither runs until
///          this ISR returns.
METL_FORCE_INLINE void wait_for_event() noexcept {
#if defined(_MSC_VER)
#if defined(_M_ARM) || defined(_M_ARM64)
  __wfe();
#else
  cpu_relax();
#endif
#elif METL_DETAIL_ARM_HINTS
  __asm__ __volatile__("wfe" ::: "memory");
#else
  cpu_relax();
#endif
}

METL_DETAIL_ABI_END
}  // namespace metl
