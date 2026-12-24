#pragma once

/// @file
/// @brief Progress guarantees for `metl/hash.hpp` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `hash_mix`, hashing an integral, enum, or pointer | wait-free, bounded |
///   | hashing a character range (`fixed_string`, `span<const char>`) | wait-free, bounded by `size()` |
///   | hashing an object by its bytes | wait-free, bounded by `sizeof(T)` |
///
/// FNV-1a costs one multiply and one xor per byte, and for a `T` hashed by its
/// object representation the byte count is `sizeof(T)` -- known at compile time.
///
/// A `const char*` is refused: its NUL scan reads past an unterminated
/// buffer. Hash a `metl::fixed_string`, a `metl::span<const char>` or a `char[N]`
/// (scanned up to its first NUL, never past N).

#include "metl/compiler.hpp"
#include "metl/detail/abi.hpp"
#include "metl/detail/addressof.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

namespace detail {

// FNV-1a constants selected at compile time based on size_t width.
template <std::size_t Width>
struct fnv_constants;

template <>
struct fnv_constants<8> {
  static constexpr std::size_t offset = static_cast<std::size_t>(0xcbf29ce484222325ULL);
  static constexpr std::size_t prime = static_cast<std::size_t>(0x100000001b3ULL);
};

template <>
struct fnv_constants<4> {
  static constexpr std::size_t offset = static_cast<std::size_t>(0x811c9dc5UL);
  static constexpr std::size_t prime = static_cast<std::size_t>(0x01000193UL);
};

using active_fnv = fnv_constants<sizeof(std::size_t)>;

// boost::hash_combine constants selected at compile time based on size_t width.
// The mixing recipe (magic constant and shift amounts) is width-specific: the
// 32-bit variant under-mixes when applied to a 64-bit seed.
template <std::size_t Width>
struct hash_combine_constants;

template <>
struct hash_combine_constants<8> {
  static constexpr std::size_t magic = static_cast<std::size_t>(0x9e3779b97f4a7c15ULL);
  static constexpr unsigned left_shift = 12;
  static constexpr unsigned right_shift = 4;
};

template <>
struct hash_combine_constants<4> {
  static constexpr std::size_t magic = static_cast<std::size_t>(0x9e3779b9UL);
  static constexpr unsigned left_shift = 6;
  static constexpr unsigned right_shift = 2;
};

using active_hash_combine = hash_combine_constants<sizeof(std::size_t)>;

// Avalanche finalizer constants selected at compile time based on size_t width.
// The hash containers mask the LOW bits of the hash (`hash & (bucket_count - 1)`)
// to pick a bucket. With an identity/low-entropy hasher that discards all high-bit
// entropy, so strided or aligned keys collide heavily. These finalizers fold high-bit
// entropy down into the low bits before masking. The 32-bit variant under-mixes when
// applied to a 64-bit value, hence the width select.
template <std::size_t Width>
struct hash_mix_constants;

template <>
struct hash_mix_constants<8> {
  // splitmix64 finalizer.
  static constexpr std::size_t m1 = static_cast<std::size_t>(0xbf58476d1ce4e5b9ULL);
  static constexpr std::size_t m2 = static_cast<std::size_t>(0x94d049bb133111ebULL);
  static constexpr unsigned s1 = 30;
  static constexpr unsigned s2 = 27;
  static constexpr unsigned s3 = 31;
};

template <>
struct hash_mix_constants<4> {
  // murmur3 fmix32 finalizer.
  static constexpr std::size_t m1 = static_cast<std::size_t>(0x85ebca6bUL);
  static constexpr std::size_t m2 = static_cast<std::size_t>(0xc2b2ae35UL);
  static constexpr unsigned s1 = 16;
  static constexpr unsigned s2 = 13;
  static constexpr unsigned s3 = 16;
};

using active_hash_mix = hash_mix_constants<sizeof(std::size_t)>;

/// @brief Avalanche/finalizer mix of a hash value before it is masked to a bucket index.
/// @param x The raw hash (e.g. `std::hash<Key>{}(key)`).
/// @return A mixed hash whose low bits depend on all input bits, so power-of-two tables that mask
///         the low bits still see high-bit entropy. Constants/shifts are width-selected from
///         `sizeof(std::size_t)` (splitmix64 for 64-bit, murmur3 fmix32 for 32-bit).
/// @note constexpr and heap-free. This is a bijection, so distinct hashes stay distinct.
METL_NODISCARD constexpr std::size_t hash_mix(std::size_t x) noexcept {
  x ^= x >> active_hash_mix::s1;
  x *= active_hash_mix::m1;
  x ^= x >> active_hash_mix::s2;
  x *= active_hash_mix::m2;
  x ^= x >> active_hash_mix::s3;
  return x;
}

// The integer a key is: itself, or an enum's underlying type. Not make_unsigned:
// libstdc++'s has no match for a 128-bit enum under Clang.
template <typename K, bool = std::is_enum_v<K>>
struct key_integer {
  using type = K;
};
template <typename K>
struct key_integer<K, true> {
  using type = std::underlying_type_t<K>;
};

/// @brief `hasher(key)`, except that an integer or enum key wider than
///        `std::size_t` hashed by `std::hash` keeps its high bits (#643, #838).
///
/// libstdc++'s `std::hash<unsigned long long>` is `static_cast<size_t>(key)`.
/// On a 32-bit `size_t` that drops the high word, so 64-bit keys that differ
/// only there (IDs, timestamps) share a hash, and `hash_mix` cannot tell them
/// apart: the table degrades to a linear scan. For exactly that case, the key
/// is folded to `size_t` here instead. Any other hasher, and every key no
/// wider than `size_t`, goes to `hasher` unchanged.
template <typename Hash, typename K>
METL_NODISCARD constexpr std::size_t hash_key(const Hash& hasher,
                                              const K& key) noexcept(noexcept(hasher(key))) {
  if constexpr (std::is_same_v<Hash, std::hash<K>> && (std::is_integral_v<K> || std::is_enum_v<K>) &&
                (sizeof(K) > sizeof(std::size_t))) {
    // May be signed: the bits a shift copies from the sign lie above the last word.
    using wide = typename key_integer<K>::type;
    wide value = static_cast<wide>(key);
    std::size_t folded = 0;
    for (std::size_t word = 0; word < sizeof(K) / sizeof(std::size_t); ++word) {
      // Mixed per word, not XORed: a plain fold maps (x << 32) | x to 0 for
      // every x.
      folded = hash_mix(folded ^ static_cast<std::size_t>(value));
      value = static_cast<wide>(value >> (8U * sizeof(std::size_t)));
    }
    return folded;
  } else {
    return hasher(key);
  }
}

}  // namespace detail

/// @brief FNV-1a hash over a contiguous unsigned char buffer.
/// @param data Pointer to the first byte to hash.
/// @param len Number of bytes to consume from `data`.
/// @return The FNV-1a hash; width follows `std::size_t`, seeded from the matching FNV offset basis.
/// @note constexpr and heap-free; the FNV prime/offset are selected from `sizeof(std::size_t)`.
METL_NODISCARD constexpr std::size_t fnv1a(const unsigned char* data, std::size_t len) noexcept {
  std::size_t hash = detail::active_fnv::offset;
  for (std::size_t i = 0; i < len; ++i) {
    hash ^= static_cast<std::size_t>(data[i]);
    hash *= detail::active_fnv::prime;
  }
  return hash;
}

/// @brief FNV-1a hash over a typed buffer, consumed byte-by-byte.
/// @tparam T Element type; its size sets how many bytes are hashed.
/// @param data Pointer to the first element; its object representation is hashed.
/// @param len Number of `T` elements to hash, i.e. `len * sizeof(T)` bytes.
/// @return The FNV-1a hash of the underlying bytes.
/// @note Not constexpr: it reinterpret_casts to bytes, which no constant expression may do. For a
///       hash in a constant expression, call the `fnv1a(const unsigned char*, std::size_t)`
///       overload, which is. Heap-free.
template <typename T>
METL_NODISCARD std::size_t fnv1a(const T* data, std::size_t len) noexcept {
  std::size_t hash = detail::active_fnv::offset;
  const unsigned char* bytes = reinterpret_cast<const unsigned char*>(data);
  // `len` counts elements: hashing only `len` bytes would ignore all
  // but the first `len` bytes of a wider buffer.
  const std::size_t byte_count = len * sizeof(T);
  for (std::size_t i = 0; i < byte_count; ++i) {
    hash ^= static_cast<std::size_t>(bytes[i]);
    hash *= detail::active_fnv::prime;
  }
  return hash;
}

/// @brief Boost-style hash combiner mixing `value` into `seed`.
/// @param seed The running hash accumulator.
/// @param value The hash value to fold in.
/// @return The combined hash. Uses the well-known boost::hash_combine recipe; the magic constant and
///         shift amounts are selected from `sizeof(std::size_t)` so 64-bit seeds get full mixing.
/// @note constexpr and heap-free.
METL_NODISCARD inline constexpr std::size_t hash_combine(std::size_t seed, std::size_t value) noexcept {
  seed ^= value + detail::active_hash_combine::magic + (seed << detail::active_hash_combine::left_shift) +
          (seed >> detail::active_hash_combine::right_shift);
  return seed;
}

namespace detail {

inline std::size_t hash_combine_all_impl(std::size_t seed) noexcept {
  return seed;
}

template <typename T, typename... Rest>
inline std::size_t hash_combine_all_impl(std::size_t seed, const T& value, const Rest&... rest) {
  seed = hash_combine(seed, std::hash<T>{}(value));
  return hash_combine_all_impl(seed, rest...);
}

// True for a type exposing `data()` -> `const char*` and `size()`: metl::fixed_string,
// metl::span<const char>, std::string_view. Such a type is hashed by its characters.
template <typename T, typename = void>
struct is_char_range : std::false_type {};

template <typename T>
struct is_char_range<
    T,
    std::void_t<decltype(std::declval<const T&>().data()), decltype(std::declval<const T&>().size())>>
    : std::is_same<std::remove_cv_t<std::remove_pointer_t<decltype(std::declval<const T&>().data())>>, char> {
};

template <typename T>
inline constexpr bool hash_char_pointer_refused_v = false;

// Widens an integral or enum value to 64 bits by VALUE, so equal values of
// different integer types widen identically. Conversion to an unsigned type is
// modular, so a negative value sign-extends: -1 becomes 2^64 - 1 from any width.
template <typename T>
constexpr std::uint64_t widen_integral(T value) noexcept {
  if constexpr (std::is_enum_v<T>) {
    return widen_integral(static_cast<std::underlying_type_t<T>>(value));
  } else {
    return static_cast<std::uint64_t>(value);
  }
}

}  // namespace detail

/// @brief Hashes a heterogeneous pack of values by chaining `std::hash<T>` and `hash_combine`.
/// @tparam Ts Types of the values to hash; each must have a valid `std::hash` specialization.
/// @param values The values to combine into a single hash.
/// @return The combined hash, or 0 for an empty pack.
/// @note Each value goes through `std::hash`, so on a 32-bit `size_t` with
///       libstdc++ a 64-bit integer contributes only its low word.
template <typename... Ts>
METL_NODISCARD inline std::size_t hash_combine_all(const Ts&... values) {
  return detail::hash_combine_all_impl(static_cast<std::size_t>(0), values...);
}

/// @brief Identity hash for integer keys.
/// @note Transparent (`is_transparent`). Returns the value cast to `std::size_t` unchanged. The
///       unordered containers mix it, so strided keys are fine there; a table that masks it
///       directly needs well-spread keys. A key wider than `std::size_t`
///       keeps only its low bits: on a 32-bit target, 64-bit keys that differ only in the high
///       word collide.
struct identity_hash {
  using is_transparent = void;

  template <typename T>
  METL_NODISCARD constexpr std::size_t operator()(const T& value) const noexcept {
    return static_cast<std::size_t>(value);
  }
};

/// @brief Transparent FNV-1a hash for use with `metl::static_unordered_map` and
///        `metl::static_unordered_set` (the flat containers compare, they never hash).
///
/// Being transparent means `find(k)` may hash a `k` of a different type from the stored key, so equal
/// values must hash equally across types. The argument is therefore hashed by VALUE where that
/// differs from its bytes:
///
/// - a character range (`data()` -> `const char*`, plus `size()`): its `size()` characters. This is
///   `metl::fixed_string` of any capacity, `metl::span<const char>` and `std::string_view`.
/// - a `const char*` or `char*`: refused, as it has no bound. Wrap it in a
///   `metl::span<const char>(text, length)`.
/// - a `char[N]` or `const char[N]`, including a string literal: the characters up to the first NUL,
///   never past N, so an unterminated buffer is safe.
///
///   All of the above hash the same characters the same way, so they interoperate.
/// - an integral or enum: its value widened to 64 bits, so `5`, `5L` and `std::uint8_t{5}` agree.
/// - anything else: its object representation, gated on `std::has_unique_object_representations`.
///   Any other pointer passes that gate and is hashed by ADDRESS, which agrees with pointer
///   equality but not with equality of what it points to.
///
/// @warning The object-representation fallback static_asserts on
///          `std::has_unique_object_representations<T>`: the type must have a unique object
///          representation (no padding, no ambiguous bit patterns such as floating point) or it will
///          not compile. Write your own hasher for other types, and for any type -- a pointer,
///          or a struct holding one -- whose equality looks past its own bytes.
/// @note A signed and an unsigned argument hash equally only when they hold the same value: `-1`
///       and `0xFFFFFFFFu` do not, although `std::equal_to<>` compares them equal after conversion.
struct fnv1a_hash {
  using is_transparent = void;

  template <typename T>
  METL_NODISCARD std::size_t operator()(const T& value) const noexcept {
    if constexpr (std::is_array_v<T> && std::is_same_v<std::remove_cv_t<std::remove_extent_t<T>>, char>) {
      // A `char[N]` or `const char[N]`: its characters up to the first NUL,
      // never past N. There is deliberately no non-template `const char*`
      // overload: a const array would prefer it to this template (a tie that
      // a non-template wins) and run past an unterminated buffer (#311).
      std::size_t len = 0;
      while (len < std::extent_v<T> && value[len] != '\0') {
        ++len;
      }
      return fnv1a(value, len);
    } else if constexpr (std::is_same_v<T, const char*> || std::is_same_v<T, char*>) {
      // A C string has no bound: a scan for its NUL reads past a buffer that
      // has none. Without this branch a pointer would pass the
      // unique-representation gate and be hashed by its ADDRESS.
      static_assert(detail::hash_char_pointer_refused_v<T>,
                    "fnv1a_hash does not hash a char pointer: its NUL scan reads past an unterminated "
                    "buffer. Hash a metl::span<const char>(text, length), a metl::fixed_string or a "
                    "char array instead.");
      return 0;
    } else if constexpr (detail::is_char_range<T>::value) {
      // Not the object representation: metl::fixed_string keeps stale bytes
      // past its terminator, so two equal strings can differ there.
      return fnv1a(value.data(), value.size());
    } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
      const std::uint64_t wide = detail::widen_integral(value);
      std::size_t hash = detail::active_fnv::offset;
      for (unsigned shift = 0; shift < 64; shift += 8) {
        hash ^= static_cast<std::size_t>((wide >> shift) & 0xFFU);
        hash *= detail::active_fnv::prime;
      }
      return hash;
    } else {
      // Hashing the raw object representation is only sound when every distinct
      // value has a unique byte pattern. For types with padding bytes or
      // floating point (-0.0 vs +0.0), two equal objects can hash differently,
      // breaking the hash/equality invariant. Gate the raw-bytes overload on
      // has_unique_object_representations; other types need their own
      // hasher. A pointer passes the gate and hashes by address, which is sound
      // exactly when equality compares addresses.
      static_assert(std::has_unique_object_representations_v<T>,
                    "fnv1a_hash default overload hashes the raw object representation, which is only "
                    "sound for types with a unique object representation (no padding / no ambiguous "
                    "bit patterns). Write your own hasher for other types.");
      return fnv1a(reinterpret_cast<const unsigned char*>(detail::addressof(value)), sizeof(T));
    }
  }
};

METL_DETAIL_ABI_END
}  // namespace metl
