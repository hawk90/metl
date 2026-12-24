#pragma once

// How the unordered containers turn a key into a bucket number: the hasher's
// result, with every input bit mixed into the low bits that pick the bucket.

#include "metl/compiler.hpp"
#include "metl/detail/abi.hpp"

#include <cstddef>
#include <functional>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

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
METL_DETAIL_ABI_END
}  // namespace metl
