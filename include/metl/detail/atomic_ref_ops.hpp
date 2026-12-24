#pragma once

// The operations behind metl::atomic_ref, one backend per target: a plain access
// with barriers on ARMv6-M, the GNU word builtins, and std::atomic elsewhere.

#include "metl/compiler.hpp"
#include "metl/detail/abi.hpp"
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
  // The pre-C++20 backport: treat an aligned trivially copyable object as a
  // std::atomic<T>. The standard does not bless this. The constructor checks the
  // alignment with METL_HARDEN, at every hardening level.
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
METL_DETAIL_ABI_END
}  // namespace metl
