#pragma once

#include "metl/attributes.hpp"
#include "metl/compiler.hpp"
#include "metl/config.hpp"

#include <atomic>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @file
/// @brief Lock policies and the `guarded<T, Lock>` wrapper.
///
/// METL does **not** template its containers on a lock policy, and that is a
/// deliberate choice rather than an omission. A container that locks each
/// operation cannot make a *compound* operation atomic — `if (!q.full())
/// q.push(x)` is still a race when both calls lock individually — so per-operation
/// locking gives the appearance of thread safety without the substance. It also
/// hides a cost inside every call, which is the opposite of what this library
/// promises.
///
/// What actually makes concurrent code correct is an explicit critical section
/// that spans the whole compound operation. `guarded<T, Lock>` is that: it owns
/// the object, hands it out only inside a locked scope, and lets one lock cover
/// as many operations as the invariant needs.
///
/// @code
/// metl::guarded<metl::fixed_vector<int, 8>, metl::irq_lock> shared;
///
/// // main loop — the check and the push are one critical section
/// shared.with([](auto& v) {
///   if (v.size() < v.capacity()) {
///     v.push_back(42);
///   }
/// });
/// @endcode
///
/// A namespace-scope `guarded` an interrupt can reach before `main()` must be
/// valid when that interrupt fires. Since C++20 `guarded` over `fixed_vector`,
/// the ring containers, `flat_map`/`flat_set`, the
/// unordered containers, `object_pool` or `fixed_function` is
/// constant-initialized (declare it `constinit` to have the compiler check). In
/// C++17 those are initialized at run time, in link order, as `std::vector` is:
/// construct the object before enabling the interrupt, or share an
/// `spsc_queue`, which is constant-initialized in every standard. `handle_pool`
/// and `mpmc_queue` are initialized at run time in every standard.
///
/// **On single-core MCUs, masking interrupts is the only correct lock between an
/// ISR and the main loop.** A spinlock there deadlocks: the ISR preempts the
/// holder and spins forever waiting for a thread that cannot run. `irq_lock` is
/// the primitive for that case, and it is the default for `guarded`.
///
/// No `spin_lock` is provided. It would only be correct on a multi-core target,
/// and single- versus multi-core is not detectable at compile time — so, unlike
/// every other capability in this library, the wrong use could not be turned
/// into a compile error. Shipping a primitive whose misuse is both easy and
/// silent is not worth the convenience; a multi-core user can build one from
/// `metl::atomic_handle` or `std::atomic_flag` with the trade-off in view.

// Whether the compiler takes GNU extended inline assembly, which is how the
// PRIMASK sequence below is written. Overridable only so a test can model a
// compiler without it; not a configuration option.
#ifndef METL_DETAIL_HAS_GNU_ASM
#if defined(__GNUC__) || defined(__clang__)
#define METL_DETAIL_HAS_GNU_ASM 1
#else
#define METL_DETAIL_HAS_GNU_ASM 0
#endif
#endif

// Whether this is a program running under a desktop or server OS, where user
// code has no interrupts of its own to mask. Overridable only so a test can
// model a bare-metal target from a hosted build; not a configuration option.
#ifndef METL_DETAIL_HOSTED_OS
#if defined(__unix__) || defined(__APPLE__) || defined(_WIN32) || defined(__EMSCRIPTEN__)
#define METL_DETAIL_HOSTED_OS 1
#else
#define METL_DETAIL_HOSTED_OS 0
#endif
#endif

/// @brief 1 when `irq_lock` really masks interrupts on this target, 0 when it
///        does not.
///
/// Real on ARM Cortex-M (the M profile) with GCC or Clang.
///
/// A program under a hosted OS (Linux, macOS, Windows) has no interrupts of its
/// own to mask, so there `irq_lock` compiles to a compiler barrier and provides
/// **no mutual exclusion** -- it exists so the same code builds and can be
/// unit-tested.
///
/// Every other target has real interrupts and no masking sequence here: ESP32
/// (Xtensa or RISC-V), Cortex-A/R, AVR, bare-metal RISC-V, and a Cortex-M built
/// by a compiler without GNU inline assembly (IAR, for example). A lock that
/// masks nothing would be a silent race there, so **using** `irq_lock` is a
/// compile error and this is 0; including the header stays fine. Pass a lock
/// policy for the target instead. On a multi-core part such as the ESP32 that
/// means the RTOS critical section (`portENTER_CRITICAL` on ESP-IDF): masking
/// the local core's interrupts would not stop the other core.
#if defined(__ARM_ARCH_PROFILE) && (__ARM_ARCH_PROFILE == 'M')
#if METL_DETAIL_HAS_GNU_ASM
#define METL_HAS_IRQ_MASKING 1
#else
#define METL_HAS_IRQ_MASKING 0
#define METL_DETAIL_IRQ_LOCK_UNAVAILABLE 1  // Cortex-M, no GNU inline assembly
#endif
#elif METL_DETAIL_HOSTED_OS
#define METL_HAS_IRQ_MASKING 0
#else
#define METL_HAS_IRQ_MASKING 0
#define METL_DETAIL_IRQ_LOCK_UNAVAILABLE 2  // real interrupts, no sequence here
#endif

/// @copydoc METL_HAS_IRQ_MASKING
inline constexpr bool has_irq_masking = (METL_HAS_IRQ_MASKING != 0);

/// @brief Lock policy that does nothing. For single-threaded use, or where the
///        caller already holds a lock.
///
/// Progress guarantee: wait-free, bounded (it is empty).
struct null_lock {
  /// State handed from `lock()` to `unlock()`. Empty here.
  using state_type = unsigned char;

  METL_NODISCARD static state_type lock() noexcept { return 0; }
  static void unlock(state_type) noexcept {}
};

/// @brief Lock policy that masks interrupts for the duration of the critical
///        section — the correct lock between an ISR and the main loop on a
///        single-core MCU.
///
/// Saves and restores `PRIMASK` rather than unconditionally re-enabling
/// interrupts. That distinction is load-bearing: an `unlock()` that simply
/// enabled interrupts would re-enable them inside a caller's own critical
/// section that had deliberately disabled them — a classic and very hard to
/// find embedded bug. Because the previous state travels with the guard rather
/// than living in the lock object, critical sections nest correctly and the lock
/// itself costs zero bytes.
///
/// Progress guarantee: wait-free, bounded — two instructions on entry, one on
/// exit. The *critical section* the caller writes is what must stay bounded;
/// interrupts are blocked for its whole duration, so keep it short.
///
/// Verified by execution, not by inspection: `tests/sync/irq_masking_test.cpp`
/// runs on an emulated Cortex-M3 in the `qemu-conformance` job, fires a real
/// SysTick interrupt, and observes that the handler does not run while this lock
/// is held — after first checking that it *does* run when the lock is not held,
/// so the result cannot be satisfied by an interrupt that never fired. It also
/// covers `guarded<>` holding the mask across a whole body, and an inner release
/// not unmasking while an outer lock is held.
///
/// @warning Under a hosted OS this is a **compiler barrier only** and provides
///          no mutual exclusion; on any other target without a masking
///          sequence, using it does not compile. See `METL_HAS_IRQ_MASKING`.
/// @warning Masks *all* maskable interrupts, including the highest-priority
///          ones, so it adds directly to worst-case interrupt latency.
/// @warning Masks the **calling core only**. On a multi-core Cortex-M, such as
///          the dual Cortex-M0+ of an RP2040, it compiles and is real, yet does
///          not stop the other core: data shared between cores needs a
///          cross-core lock (the RP2040's hardware spinlocks, or the SDK's
///          critical section) as the `Lock` policy instead.
/// @pre Privileged execution: Handler mode, or Thread mode with
///      `CONTROL.nPRIV` clear. Unprivileged code, such as an RTOS task under an
///      MPU, executes `CPSID` as a no-op without a fault, so the lock masks
///      nothing. At `METL_HARDENING_DEBUG`, `lock()` reads `PRIMASK` back and
///      asserts; at the other levels the race is silent.
struct irq_lock {
  /// Saved `PRIMASK` on Cortex-M; unused elsewhere.
  using state_type = std::uint32_t;

#ifdef METL_DETAIL_IRQ_LOCK_UNAVAILABLE
  // Templates only so that the static_assert fires where irq_lock is USED, not
  // in every translation unit that includes this header.
  template <typename Unused = void>
  METL_NODISCARD static state_type lock() noexcept {
#if METL_DETAIL_IRQ_LOCK_UNAVAILABLE == 1
    static_assert(sizeof(Unused*) == 0,
                  "metl::irq_lock has no PRIMASK sequence for this compiler on a Cortex-M target: "
                  "it would compile to a lock that masks nothing. Supply a lock policy built on "
                  "your compiler's intrinsics (state_type, lock(), unlock(state_type))");
#else
    static_assert(sizeof(Unused*) == 0,
                  "metl::irq_lock cannot mask interrupts on this target: it would compile to a "
                  "lock that masks nothing. Supply a lock policy for the target (state_type, "
                  "lock(), unlock(state_type)) -- on a multi-core part such as the ESP32, the "
                  "RTOS critical section");
#endif
    return 0;
  }
  template <typename Unused = void>
  static void unlock(state_type) noexcept {
    static_assert(sizeof(Unused*) == 0, "metl::irq_lock cannot mask interrupts on this target");
  }
#else
  METL_NODISCARD static state_type lock() noexcept {
#if METL_HAS_IRQ_MASKING
    state_type previous = 0;
    __asm__ __volatile__("mrs %0, primask" : "=r"(previous)::"memory");
    __asm__ __volatile__("cpsid i" ::: "memory");
    // Unprivileged Thread mode ignores CPSID without a fault (#571).
    METL_DASSERT(primask_set());
    return previous;
#else
    // No interrupts to mask: keep the compiler barrier so the critical section
    // is at least not reordered away, and document that it is not a lock.
    std::atomic_signal_fence(std::memory_order_seq_cst);
    return 0;
#endif
  }

  static void unlock(state_type previous) noexcept {
#if METL_HAS_IRQ_MASKING
    // Restore, never blanket-enable: `previous` is 1 when the caller already had
    // interrupts disabled, and this must leave them that way.
    __asm__ __volatile__("msr primask, %0" ::"r"(previous) : "memory");
#else
    (void)previous;
    std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
  }

 private:
#if METL_HAS_IRQ_MASKING
  METL_NODISCARD static bool primask_set() noexcept {
    state_type current = 0;
    __asm__ __volatile__("mrs %0, primask" : "=r"(current)::"memory");
    return (current & 1u) != 0;
  }
#endif
#endif
};

namespace detail {

template <typename Lock, typename = void>
struct is_lock_policy : std::false_type {};

template <typename Lock>
struct is_lock_policy<
    Lock,
    std::void_t<typename Lock::state_type,
                decltype(Lock::unlock(std::declval<typename Lock::state_type>())),
                std::enable_if_t<std::is_convertible_v<decltype(Lock::lock()), typename Lock::state_type>>>>
    : std::true_type {};

}  // namespace detail

/// @brief RAII critical section over a lock policy.
///
/// Holds the state returned by `Lock::lock()`, so nesting works and the policy
/// itself stays stateless.
///
/// @tparam Lock A lock policy: `null_lock`, `irq_lock`, or any type with
///         `state_type`, `lock()` and `unlock(state_type)`.
template <typename Lock>
class scoped_lock {
  static_assert(detail::is_lock_policy<Lock>::value,
                "metl lock policy needs a state_type and static lock() and unlock(state_type)");

 public:
  /// @note noexcept exactly when `Lock::lock()` is.
  scoped_lock() noexcept(noexcept(Lock::lock())) : state_(Lock::lock()) {}
  ~scoped_lock() { Lock::unlock(state_); }

  scoped_lock(const scoped_lock&) = delete;
  scoped_lock& operator=(const scoped_lock&) = delete;
  scoped_lock(scoped_lock&&) = delete;
  scoped_lock& operator=(scoped_lock&&) = delete;

 private:
  typename Lock::state_type state_;
};

/// @brief Owns a `T` and hands it out only inside a critical section.
///
/// The alternative to templating every container on a lock policy. One `with()`
/// call can span as many operations as the invariant requires, which is what
/// correctness actually needs — a per-operation lock cannot make `if (!full())
/// push()` atomic no matter how carefully each half is locked.
///
/// There is intentionally no `get()` or `operator->`: handing out an unguarded
/// reference would make the wrapper decorative.
///
/// @tparam T Guarded value type.
/// @tparam Lock Lock policy; defaults to `irq_lock`, the correct choice for
///         ISR↔main-loop sharing on a single-core MCU, from privileged code
///         only (see `irq_lock`). On a multi-core Cortex-M such as the RP2040
///         the default compiles but guards one core only: data the other core
///         touches needs a cross-core lock policy.
///
/// Progress guarantee: whatever `Lock` and the caller's lambda provide. With
/// `irq_lock` and a bounded body it is blocking-bounded, which is acceptable
/// under docs/SCOPE.md; an unbounded body would not be.
///
/// @note Not copyable or movable: moving a guarded object while another context
///       may be inside `with()` cannot be made safe.
template <typename T, typename Lock = irq_lock>
class guarded {
  static_assert(std::is_object_v<T> && !std::is_array_v<T>, METL_DETAIL_OBJECT_TYPE_MESSAGE);
  static_assert(detail::is_lock_policy<Lock>::value,
                "metl lock policy needs a state_type and static lock() and unlock(state_type)");

 public:
  using value_type = T;
  using lock_type = Lock;

  constexpr guarded() = default;

  /// Constructs the guarded value in place.
  /// @note Excluded from the one-argument case where the argument is itself a
  ///       `guarded`. Without that, this unconstrained template beats the
  ///       deleted copy constructor for a non-const lvalue (`guarded g2(g1);`),
  ///       and the diagnostic comes from failing to construct `T` from a
  ///       `guarded&` instead of saying that copying is deleted.
  template <typename... Args,
            typename = std::enable_if_t<!(sizeof...(Args) == 1 &&
                                          (std::is_same_v<std::decay_t<Args>, guarded> || ...))>>
  explicit constexpr guarded(Args&&... args) : value_(std::forward<Args>(args)...) {}

  guarded(const guarded&) = delete;
  guarded& operator=(const guarded&) = delete;
  guarded(guarded&&) = delete;
  guarded& operator=(guarded&&) = delete;

  /// Runs `fn(value)` with the lock held and returns whatever `fn` returns.
  /// @param fn Callable taking `T&`. Keep it short: with `irq_lock` this is the
  ///        window during which interrupts are masked.
  ///
  /// @warning **Do not return a reference to the guarded value.** The return type
  ///          is deduced, so `with([](auto& v) -> auto& { return v; })` compiles
  ///          and hands back a reference that outlives the critical section --
  ///          the very thing this class refuses to provide a `get()` for.
  ///          Return a copy, or do the work inside the callable.
  ///
  ///          This is a documented hazard rather than a compile error because
  ///          a `static_assert` rejecting a returned `T&` would reject correct
  ///          code. For `guarded<int>`, a callable returning `int&` to an
  ///          unrelated global is indistinguishable *by type* from one returning
  ///          the guarded `int&`. A check that fails valid code is worse than a
  ///          warning that names the hazard.
  template <typename Fn>
  decltype(auto) with(Fn&& fn) {
    scoped_lock<Lock> guard;
    return std::forward<Fn>(fn)(value_);
  }

  /// @copydoc with
  /// @note The const overload hands the callable a `const T&`, not a `T&`.
  template <typename Fn>
  decltype(auto) with(Fn&& fn) const {
    scoped_lock<Lock> guard;
    return std::forward<Fn>(fn)(value_);
  }

 private:
  T value_{};
};

METL_DETAIL_ABI_END
}  // namespace metl
