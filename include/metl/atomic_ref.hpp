#pragma once

/// @file
/// @brief Progress guarantees for `metl::atomic_ref` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `load`, `store` (lock-free `T`) | wait-free, bounded |
///   | `compare_exchange_weak` (lock-free `T`) | wait-free, bounded -- one attempt |
///   | `exchange`, `compare_exchange_strong` | **lock-free**, not wait-free |
///   | `fetch_add`, `fetch_sub`, `fetch_and`, `fetch_or`, `fetch_xor` | **lock-free**, not wait-free |
///   | `load`, `store` on a non-lock-free `T` | **no METL guarantee** -- see below |
///   | read-modify-write on a non-lock-free `T` | does not compile |
///
/// On ARMv7-M and other load-linked/store-conditional machines a single
/// `compare_exchange_weak` is one `LDREX`/`STREX` attempt with no loop: it is
/// allowed to fail spuriously, so it never retries. The other read-modify-write
/// operations must not fail spuriously, so they lower to an `LDREX`/`STREX` retry
/// loop, and the retry count is not bounded: a thread can lose the reservation
/// arbitrarily many times. Under docs/SCOPE.md section 1 that restricts them to
/// multi-core use -- never between an ISR and the main loop on a single core.
/// There, the preempting ISR's operation runs to completion (barring a
/// higher-priority interrupt), and it is the main loop's retry that fails,
/// because exception entry and return clear the exclusive monitor. Each
/// interrupt that lands inside the window costs the main loop another attempt,
/// so its progress is bounded only by the interrupt rate, not by anything this
/// header controls. Mask interrupts there instead.
///
/// When `std::atomic<T>::is_always_lock_free` is false, the standard library
/// implements the operation with an address-keyed lock pool that METL does not own
/// and cannot bound. The read-modify-write operations refuse such a `T` with a
/// `static_assert`; `load` and `store` still compile, and METL states no
/// guarantee for them (except the ARMv6-M plain access below). Check
/// `is_always_lock_free` before using `atomic_ref` on any path with a deadline.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/word_atomic.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

namespace detail {

template <typename T>
inline std::atomic<T>* atomic_ref_cast(T* ptr) noexcept {
  // The pre-C++20 backport: reinterpret an aligned trivially-copyable
  // object as a std::atomic<T>. The standard does not formally bless
  // this, but it is the technique std::atomic_ref is specified to be
  // equivalent to on every implementation that ships it. The caller checks
  // alignment with METL_HARDEN in the constructor, at every hardening level.
  return reinterpret_cast<std::atomic<T>*>(ptr);
}

// Padding bits take part in std::atomic<T>'s byte-wise compare-exchange, so two
// objects with equal members can compare unequal. std::atomic_ref compares
// value bits only; clearing padding with the compiler's builtin gets the same.
#if METL_HAS_BUILTIN(__builtin_clear_padding)
template <typename T>
inline constexpr bool atomic_ref_ignores_padding_v = !std::has_unique_object_representations_v<T>;

template <typename T>
inline void atomic_ref_clear_padding(T& value) noexcept {
  __builtin_clear_padding(metl::detail::addressof(value));
}
#else
template <typename T>
inline constexpr bool atomic_ref_ignores_padding_v = false;

template <typename T>
inline void atomic_ref_clear_padding(T& /*value*/) noexcept {}
#endif

// Operations on the object's bytes, through an unsigned integer of the same
// size, which the constructor's alignment check makes a valid atomic access.
// Used for every T whose bytes are not all value bits, or that is aligned below
// its size (`struct { char; short; }`). std::atomic's are wrong or unavailable
// there:
// - libstdc++'s compare-exchange clears the padding of `expected` but compares
//   it with the object's bytes as they are, so on an object whose padding was
//   never cleared it can never succeed;
// - for a T aligned below its size, libstdc++ calls the generic __atomic_load,
//   __atomic_store, __atomic_exchange and __atomic_compare_exchange, which Clang
//   11 leaves to libatomic, absent on bare metal.
#ifdef __GNUC__
template <typename T>
inline constexpr bool atomic_ref_uses_word_v =
    !std::has_unique_object_representations_v<T> || alignof(T) < sizeof(T);

template <std::size_t Size>
struct atomic_ref_word;
template <>
struct atomic_ref_word<1> {
  using type __attribute__((__may_alias__)) = std::uint8_t;
};
template <>
struct atomic_ref_word<2> {
  using type __attribute__((__may_alias__)) = std::uint16_t;
};
template <>
struct atomic_ref_word<4> {
  using type __attribute__((__may_alias__)) = std::uint32_t;
};
template <>
struct atomic_ref_word<8> {
  using type __attribute__((__may_alias__)) = std::uint64_t;
};

constexpr int atomic_ref_gnu_order(std::memory_order order) noexcept {
  switch (order) {
    case std::memory_order_relaxed:
      return __ATOMIC_RELAXED;
    case std::memory_order_consume:
    case std::memory_order_acquire:
      return __ATOMIC_ACQUIRE;
    case std::memory_order_release:
      return __ATOMIC_RELEASE;
    case std::memory_order_acq_rel:
      return __ATOMIC_ACQ_REL;
    case std::memory_order_seq_cst:
      break;
  }
  return __ATOMIC_SEQ_CST;
}

// The failure order of a compare-exchange may not release: release becomes
// relaxed and acq_rel becomes acquire, as std::atomic derives it.
constexpr int atomic_ref_gnu_failure_order(std::memory_order order) noexcept {
  switch (order) {
    case std::memory_order_release:
      return __ATOMIC_RELAXED;
    case std::memory_order_acq_rel:
      return __ATOMIC_ACQUIRE;
    case std::memory_order_relaxed:
    case std::memory_order_consume:
    case std::memory_order_acquire:
    case std::memory_order_seq_cst:
      break;
  }
  return atomic_ref_gnu_order(order);
}

// A T from a word's bytes. T need not be default-constructible, so the bytes
// go into raw storage, as libstdc++'s std::atomic<T>::load does.
template <typename T, typename Word>
inline T atomic_ref_from_word(const Word& bits) noexcept {
  alignas(T) unsigned char buffer[sizeof(T)];
  std::memcpy(buffer, &bits, sizeof(T));
  return *std::launder(reinterpret_cast<T*>(buffer));
}

// ARMv6-M (Cortex-M0, M0+): Clang has no lock-free atomics there and calls
// __atomic_load_4 and __atomic_store_4 even for a relaxed word, which bare
// metal does not provide or implements with a lock (#585). A word or smaller is
// loaded and stored the way word_atomic does it on every compiler, so the GCC
// builds CI runs on an M0 exercise the same code. Read-modify-write operations
// still need the library there, as the class notes say.
template <typename T>
inline constexpr bool atomic_ref_plain_access_v = METL_DETAIL_WORD_ATOMIC_ARMV6M && sizeof(T) <= 4;

template <typename T>
METL_NODISCARD inline T atomic_ref_load(T* object, std::memory_order order) noexcept {
#if METL_DETAIL_WORD_ATOMIC_ARMV6M
  if constexpr (atomic_ref_plain_access_v<T>) {
    using word = typename atomic_ref_word<sizeof(T)>::type;
    return atomic_ref_from_word<T>(word_atomic_load(reinterpret_cast<const volatile word*>(object), order));
  } else
#endif
      if constexpr (atomic_ref_uses_word_v<T>) {
    using word = typename atomic_ref_word<sizeof(T)>::type;
    return atomic_ref_from_word<T>(
        __atomic_load_n(reinterpret_cast<word*>(object), atomic_ref_gnu_order(order)));
  } else {
    return atomic_ref_cast(object)->load(order);
  }
}

template <typename T>
inline void atomic_ref_store(T* object, const T& desired, std::memory_order order) noexcept {
#if METL_DETAIL_WORD_ATOMIC_ARMV6M
  if constexpr (atomic_ref_plain_access_v<T>) {
    using word = typename atomic_ref_word<sizeof(T)>::type;
    word wanted;
    std::memcpy(&wanted, metl::detail::addressof(desired), sizeof(T));
    word_atomic_store(reinterpret_cast<volatile word*>(object), wanted, order);
  } else
#endif
      if constexpr (atomic_ref_uses_word_v<T>) {
    using word = typename atomic_ref_word<sizeof(T)>::type;
    word wanted;
    std::memcpy(&wanted, metl::detail::addressof(desired), sizeof(T));
    __atomic_store_n(reinterpret_cast<word*>(object), wanted, atomic_ref_gnu_order(order));
  } else {
    atomic_ref_cast(object)->store(desired, order);
  }
}

template <typename T>
METL_NODISCARD inline T atomic_ref_exchange(T* object, const T& desired, std::memory_order order) noexcept {
  if constexpr (atomic_ref_uses_word_v<T>) {
    using word = typename atomic_ref_word<sizeof(T)>::type;
    word wanted;
    std::memcpy(&wanted, metl::detail::addressof(desired), sizeof(T));
    return atomic_ref_from_word<T>(
        __atomic_exchange_n(reinterpret_cast<word*>(object), wanted, atomic_ref_gnu_order(order)));
  } else {
    return atomic_ref_cast(object)->exchange(desired, order);
  }
}

template <typename T>
METL_NODISCARD inline bool try_atomic_ref_exchange_bytes(
    T* object, T& expected, const T& desired, std::memory_order order, bool weak) noexcept {
  using word = typename atomic_ref_word<sizeof(T)>::type;
  const int success = atomic_ref_gnu_order(order);
  const int failure = atomic_ref_gnu_failure_order(order);
  word held;
  word wanted;
  std::memcpy(&held, metl::detail::addressof(expected), sizeof(T));
  std::memcpy(&wanted, metl::detail::addressof(desired), sizeof(T));
  const bool exchanged =
      __atomic_compare_exchange_n(reinterpret_cast<word*>(object), &held, wanted, weak, success, failure);
  // T is trivially copyable, so copying its bytes is valid. The void* cast
  // keeps GCC's -Wclass-memaccess quiet for a T with no default constructor.
  std::memcpy(static_cast<void*>(metl::detail::addressof(expected)), &held, sizeof(T));
  return exchanged;
}
#else
// Elsewhere (MSVC) every operation is std::atomic's.
template <typename T>
inline constexpr bool atomic_ref_uses_word_v = false;

template <typename T>
METL_NODISCARD inline T atomic_ref_load(T* object, std::memory_order order) noexcept {
  return atomic_ref_cast(object)->load(order);
}

template <typename T>
inline void atomic_ref_store(T* object, const T& desired, std::memory_order order) noexcept {
  atomic_ref_cast(object)->store(desired, order);
}

template <typename T>
METL_NODISCARD inline T atomic_ref_exchange(T* object, const T& desired, std::memory_order order) noexcept {
  return atomic_ref_cast(object)->exchange(desired, order);
}

template <typename T>
METL_NODISCARD inline bool try_atomic_ref_exchange_bytes(
    T* object, T& expected, const T& desired, std::memory_order order, bool weak) noexcept {
  return weak ? atomic_ref_cast(object)->compare_exchange_weak(expected, desired, order)
              : atomic_ref_cast(object)->compare_exchange_strong(expected, desired, order);
}
#endif

}  // namespace detail

/// @brief C++17 backport of `std::atomic_ref<T>` over an externally-owned object.
///
/// Provides atomic operations on an object it does NOT own. No dynamic allocation.
/// The referenced object must be trivially copyable, 1/2/4/8 bytes, and suitably
/// aligned; alignment is asserted at construction.
///
/// @tparam T Trivially-copyable value type (size 1, 2, 4, or 8 bytes).
/// @note All operations are atomic and thread-safe when every access to the
///       referenced object goes through an `atomic_ref`. The default memory order
///       is `std::memory_order_seq_cst`.
/// @warning The referenced object must outlive this reference, and while any
///          `atomic_ref` is in use it must not be accessed non-atomically.
/// @pre The referenced object must be aligned to `required_alignment`.
///
/// @warning **On a bare-metal target, an 8-byte `T` may not link.** ARMv7-M has
///          no 64-bit atomic instruction, so `std::atomic<T>` lowers to
///          `__atomic_load_8` / `__atomic_store_8`, and bare-metal toolchains
///          ship no libatomic to satisfy them — the failure is an undefined
///          reference at link time, not a compile error. Check
///          `is_always_lock_free` when the target may be an MCU, or keep `T`
///          to 4 bytes or fewer there.
///
/// @note On ARMv6-M (Cortex-M0, M0+) `load` and `store` of a `T` of 4 bytes or
///       fewer are a plain aligned access with DMB barriers on every compiler,
///       as GCC emits them, though `is_always_lock_free` is false there: Clang
///       would otherwise call `__atomic_load_4` (#585). The read-modify-write
///       operations do not compile on that core.
template <typename T>
class atomic_ref {
  static_assert(std::is_trivially_copyable_v<T>, "atomic_ref requires a trivially copyable type");
  static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8,
                "atomic_ref supports 1/2/4/8 byte types");
  // The backport reinterprets the referenced T as std::atomic<T>, so the two must
  // be layout-compatible in size — otherwise an atomic op would read/write past
  // the object. Standard libraries keep sizeof(atomic<T>) == sizeof(T) even for
  // NON-lock-free T (the lock lives in an external address-keyed pool, not in the
  // object), which is exactly why std::atomic_ref works on non-lock-free types
  // too; so we require size-compatibility, not lock-freedom. Any stricter
  // alignment std::atomic<T> demands is enforced at construction via
  // required_alignment. (is_always_lock_free is still exposed below for callers
  // that want to branch on it — e.g. avoiding a lock-pool hop on Cortex-M0.)
  static_assert(sizeof(std::atomic<T>) == sizeof(T),
                "atomic_ref requires std::atomic<T> to be the same size as T");

  // The read-modify-write operations need a lock-free std::atomic<T>. Without
  // one they compile to __atomic_* library calls, which bare metal does not
  // provide or implements with a lock an ISR can deadlock against. A class
  // template's member is instantiated only when it is used, so each static_assert
  // fires only at a call, and load and store stay available for every T.
#define METL_DETAIL_ATOMIC_REF_RMW_MESSAGE                                                        \
  "metl::atomic_ref read-modify-write operations (exchange, compare_exchange_*, fetch_*) need a " \
  "lock-free std::atomic<T>; this one would call the atomic library or a lock. ARMv6-M "          \
  "(Cortex-M0/M0+) has none for any T, and ARMv7-M none for an 8-byte T. Use load and store, "    \
  "or mask interrupts around the update."

 public:
  using value_type = T;

  /// @brief Alignment the referenced object must satisfy for atomic access.
  static constexpr std::size_t required_alignment = alignof(std::atomic<T>);
  /// @brief True if operations on @c T are always lock-free on this platform.
  static constexpr bool is_always_lock_free = std::atomic<T>::is_always_lock_free;

  /// @brief Bind the reference to an existing object.
  /// @param obj Object to operate on atomically; must outlive this reference.
  /// @pre @c obj must be aligned to `required_alignment`.
  explicit atomic_ref(T& obj) noexcept : ptr_(detail::addressof(obj)) {
    METL_HARDEN((reinterpret_cast<std::uintptr_t>(ptr_) % required_alignment) == 0u);
  }

  atomic_ref(const atomic_ref&) noexcept = default;
  atomic_ref& operator=(const atomic_ref&) = delete;

  /// @brief Atomically read the current value.
  /// @param order Memory order for the load.
  /// @return The value observed.
  T load(std::memory_order order = std::memory_order_seq_cst) const noexcept {
    return detail::atomic_ref_load(ptr_, order);
  }

  /// @brief Atomically overwrite the value.
  /// @param desired New value to store.
  /// @param order Memory order for the store.
  void store(T desired, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    detail::atomic_ref_clear_padding(desired);
    detail::atomic_ref_store(ptr_, desired, order);
  }

  /// @brief Atomically replace the value and return the previous one.
  /// @param desired New value to store.
  /// @param order Memory order for the read-modify-write.
  /// @return The value held before the exchange.
  T exchange(T desired, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    detail::atomic_ref_clear_padding(desired);
    return detail::atomic_ref_exchange(ptr_, desired, order);
  }

  /// @brief Atomic strong compare-and-exchange.
  /// @param expected In/out: expected value; updated to the actual value on failure.
  /// @param desired Value stored if the comparison succeeds.
  /// @param order Memory order for the operation.
  /// @return True on success; false if the current value did not match @c expected.
  /// @note For a `T` with padding bits, only the value bits are compared, as
  ///       `std::atomic_ref` does, where the compiler provides
  ///       `__builtin_clear_padding` (GCC 11 and later, recent Clang). Without
  ///       it (Apple clang 21, MSVC) a padding-only difference makes the
  ///       exchange fail and report the held value, as `weak` may at any time.
  METL_NODISCARD bool compare_exchange_strong(
      T& expected, T desired, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    if constexpr (detail::atomic_ref_ignores_padding_v<T>) {
      detail::atomic_ref_clear_padding(desired);
      T held = expected;
      detail::atomic_ref_clear_padding(held);
      const T wanted = held;
      for (;;) {
        if (detail::try_atomic_ref_exchange_bytes(ptr_, held, desired, order, false)) {
          return true;
        }
        T found = held;
        detail::atomic_ref_clear_padding(found);
        if (std::memcmp(metl::detail::addressof(found), metl::detail::addressof(wanted), sizeof(T)) != 0) {
          expected = held;
          return false;
        }
        // Only the padding differed. Retry with the bytes actually held: that
        // attempt fails only if another thread stored in between.
      }
    } else if constexpr (detail::atomic_ref_uses_word_v<T>) {
      return detail::try_atomic_ref_exchange_bytes(ptr_, expected, desired, order, false);
    } else {
      return detail::atomic_ref_cast(ptr_)->compare_exchange_strong(expected, desired, order);
    }
  }

  /// @brief Atomic weak compare-and-exchange (may fail spuriously).
  /// @param expected In/out: expected value; updated to the actual value on failure.
  /// @param desired Value stored if the comparison succeeds.
  /// @param order Memory order for the operation.
  /// @return True on success; false otherwise (including spurious failure).
  METL_NODISCARD bool compare_exchange_weak(
      T& expected, T desired, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    detail::atomic_ref_clear_padding(desired);
    if constexpr (detail::atomic_ref_uses_word_v<T>) {
      return detail::try_atomic_ref_exchange_bytes(ptr_, expected, desired, order, true);
    } else {
      return detail::atomic_ref_cast(ptr_)->compare_exchange_weak(expected, desired, order);
    }
  }

  // Integral-only fetch operations. SFINAE on a defaulted dependent
  // template parameter so the method only participates in overload
  // resolution when T is integral (and non-bool).

  /// @brief Atomically add and return the previous value (integral @c T only).
  /// @param arg Value to add.
  /// @param order Memory order for the read-modify-write.
  /// @return The value held before the addition.
  template <typename U = T, typename = std::enable_if_t<std::is_integral_v<U> && !std::is_same_v<U, bool>>>
  T fetch_add(T arg, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    return detail::atomic_ref_cast(ptr_)->fetch_add(arg, order);
  }

  /// @brief Atomically subtract and return the previous value (integral @c T only).
  /// @param arg Value to subtract.
  /// @param order Memory order for the read-modify-write.
  /// @return The value held before the subtraction.
  template <typename U = T, typename = std::enable_if_t<std::is_integral_v<U> && !std::is_same_v<U, bool>>>
  T fetch_sub(T arg, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    return detail::atomic_ref_cast(ptr_)->fetch_sub(arg, order);
  }

  /// @brief Atomically bitwise-AND and return the previous value (integral @c T only).
  /// @param arg Value to AND with.
  /// @param order Memory order for the read-modify-write.
  /// @return The value held before the operation.
  template <typename U = T, typename = std::enable_if_t<std::is_integral_v<U> && !std::is_same_v<U, bool>>>
  T fetch_and(T arg, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    return detail::atomic_ref_cast(ptr_)->fetch_and(arg, order);
  }

  /// @brief Atomically bitwise-OR and return the previous value (integral @c T only).
  /// @param arg Value to OR with.
  /// @param order Memory order for the read-modify-write.
  /// @return The value held before the operation.
  template <typename U = T, typename = std::enable_if_t<std::is_integral_v<U> && !std::is_same_v<U, bool>>>
  T fetch_or(T arg, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    return detail::atomic_ref_cast(ptr_)->fetch_or(arg, order);
  }

  /// @brief Atomically bitwise-XOR and return the previous value (integral @c T only).
  /// @param arg Value to XOR with.
  /// @param order Memory order for the read-modify-write.
  /// @return The value held before the operation.
  template <typename U = T, typename = std::enable_if_t<std::is_integral_v<U> && !std::is_same_v<U, bool>>>
  T fetch_xor(T arg, std::memory_order order = std::memory_order_seq_cst) const noexcept {
    static_assert(is_always_lock_free, METL_DETAIL_ATOMIC_REF_RMW_MESSAGE);
    return detail::atomic_ref_cast(ptr_)->fetch_xor(arg, order);
  }

 private:
  T* ptr_;
};

#undef METL_DETAIL_ATOMIC_REF_RMW_MESSAGE

METL_DETAIL_ABI_END
}  // namespace metl
