#pragma once

/// @file
/// @brief Which slot holds which key, for the unordered containers. Internal.
///
/// The elements sit in an array of `Capacity` slots that never move. This class
/// holds only numbers: for each bucket the first slot of its chain, for each
/// slot the next one in the chain, and which slots are live. It never sees an
/// element, so the map and the set share it.
///
/// Chains rather than open addressing, because erasing from a chain leaves
/// nothing behind: there are no tombstones, so no insert ever has to rebuild the
/// table (#699). Links are slot numbers in the smallest type that fits, not
/// pointers, so a link costs one or two bytes up to 65535 slots.

#include "metl/attributes.hpp"
#include "metl/bit.hpp"
#include "metl/config.hpp"
#include "metl/detail/abi.hpp"
#include "metl/detail/bitset.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @brief True for a key compared in one or two instructions. For any other key
///        the index keeps one byte of each element's hash and compares that
///        first, which skips most comparisons with a different key. For these
///        the byte costs more than it saves (measured, #699).
template <typename Key>
inline constexpr bool cheap_to_compare_v =
    std::is_integral_v<Key> || std::is_enum_v<Key> || std::is_pointer_v<Key>;

/// @brief One byte of each element's hash; empty when @p Tagged is false.
template <std::size_t Slots, bool Tagged>
class hash_tags {
 protected:
  // The top byte: the bucket comes from the low bits.
  static constexpr unsigned char tag_of(std::size_t hash) noexcept {
    return static_cast<unsigned char>(hash >> ((sizeof(std::size_t) - 1U) * 8U));
  }
  METL_NODISCARD constexpr bool may_match(std::size_t slot, std::size_t hash) const noexcept {
    return tags_[slot] == tag_of(hash);
  }
  constexpr void set_tag(std::size_t slot, std::size_t hash) noexcept { tags_[slot] = tag_of(hash); }
  void swap_tags(hash_tags& other) noexcept { std::swap(tags_, other.tags_); }

 private:
  unsigned char tags_[Slots] = {};
};

template <std::size_t Slots>
class hash_tags<Slots, false> {
 protected:
  METL_NODISCARD static constexpr bool may_match(std::size_t /*slot*/, std::size_t /*hash*/) noexcept {
    return true;
  }
  static constexpr void set_tag(std::size_t /*slot*/, std::size_t /*hash*/) noexcept {}
  static constexpr void swap_tags(hash_tags& /*other*/) noexcept {}
};

/// @brief Buckets, chains, live slots and unused slots for up to @p Capacity elements.
/// @note A `hash` argument is the mixed hash: its low bits pick the bucket.
template <std::size_t Capacity, bool Tagged>
class chained_index : hash_tags<Capacity == 0 ? 1 : Capacity, Tagged> {
  using tags = hash_tags<Capacity == 0 ? 1 : Capacity, Tagged>;

 public:
  using size_type = std::size_t;

  static constexpr size_type slot_count = Capacity == 0 ? 1 : Capacity;
  static constexpr size_type bucket_count = bit_ceil(slot_count);
  static constexpr size_type npos = static_cast<size_type>(-1);

  using live_set = bitset<slot_count>;

  // A slot number plus one, so that 0 ends a chain and an empty index is all
  // zeros. An enum, because a plain `unsigned char` may alias anything, which
  // makes the compiler reload other members after each store (#698).
  using link_rep = std::conditional_t<
      (slot_count <= 0xFFU),
      std::uint8_t,
      std::conditional_t<(slot_count <= 0xFFFFU),
                         std::uint16_t,
                         std::conditional_t<(slot_count <= 0xFFFFFFFFU), std::uint32_t, std::uint64_t>>>;
  enum class link : link_rep { none = 0 };

  static constexpr size_type slot_of(link l) noexcept { return static_cast<size_type>(l) - 1U; }

  constexpr chained_index() noexcept = default;

  METL_NODISCARD bool is_live(size_type slot) const noexcept { return live_.test(slot); }
  METL_NODISCARD const live_set& live() const noexcept { return live_; }

  /// @brief The slot of the element @p equal accepts, or @c npos.
  template <typename Equal>
  METL_NODISCARD size_type find(size_type hash, const Equal& equal) const
      noexcept(noexcept(equal(size_type{0}))) {
    for (link at = heads_[bucket_of(hash)]; at != link::none; at = next_of(slot_of(at))) {
      const size_type slot = slot_of(at);
      if (tags::may_match(slot, hash) && equal(slot)) {
        return slot;
      }
    }
    return npos;
  }

  /// @brief The link that leads to the element @p equal accepts, or null.
  ///        `detach` takes it.
  template <typename Equal>
  METL_NODISCARD link* find_link(size_type hash, const Equal& equal) noexcept(noexcept(equal(size_type{0}))) {
    for (link* at = &heads_[bucket_of(hash)]; *at != link::none; at = &next_of(slot_of(*at))) {
      const size_type slot = slot_of(*at);
      if (tags::may_match(slot, hash) && equal(slot)) {
        return at;
      }
    }
    return nullptr;
  }

  /// @brief The link that leads to live @p slot, whose key hashes to @p hash.
  METL_NODISCARD link* link_to(size_type slot, size_type hash) noexcept {
    link* at = &heads_[bucket_of(hash)];
    while (*at != link_for(slot)) {
      // A hasher that answers differently for the same key gets to the end of a
      // chain, whose slot_of is npos.
      METL_HARDEN(slot_of(*at) < slot_count);
      at = &next_of(slot_of(*at));
    }
    return at;
  }

  /// @brief The same without the hash: looks through every chain.
  METL_NODISCARD link* link_to(size_type slot) noexcept {
    for (size_type bucket = 0;; ++bucket) {
      METL_HARDEN(bucket < bucket_count);
      for (link* at = &heads_[bucket]; *at != link::none; at = &next_of(slot_of(*at))) {
        if (*at == link_for(slot)) {
          return at;
        }
      }
    }
  }

  /// @brief The slot the next `attach` must use. Aborts, at every hardening
  ///        level, if @p Capacity slots are live.
  METL_NODISCARD size_type unused_slot() const noexcept {
    const size_type slot = freed_ != link::none ? slot_of(freed_) : static_cast<size_type>(used_);
    METL_HARDEN(slot < slot_count);
    return slot;
  }

  /// @brief Makes @p slot, from `unused_slot`, live and first in its chain.
  void attach(size_type slot, size_type hash) noexcept {
    if (freed_ != link::none) {
      freed_ = next_[slot];
    } else {
      ++used_;
    }
    link& head = heads_[bucket_of(hash)];
    next_[slot] = head;
    head = link_for(slot);
    tags::set_tag(slot, hash);
    live_.set(slot);
  }

  /// @brief Takes the element @p at leads to out of its chain.
  /// @return Its slot, now unused.
  size_type detach(link* at) noexcept {
    const link gone = *at;
    const size_type slot = slot_of(gone);
    *at = next_[slot];
    next_[slot] = freed_;
    freed_ = gone;
    live_.reset(slot);
    return slot;
  }

  /// @brief The first link of @p bucket's chain, for emptying it.
  METL_NODISCARD link* head(size_type bucket) noexcept { return &heads_[bucket]; }

  /// @brief Forgets every element.
  void reset() noexcept {
    for (link& head : heads_) {
      head = link::none;
    }
    freed_ = link::none;
    used_ = first_unused;
    live_.reset();
  }

  /// @brief Records that an element moved into or out of @p slot during a swap.
  void set_live(size_type slot, bool live) noexcept {
    if (live) {
      live_.set(slot);
    } else {
      live_.reset(slot);
    }
  }

  /// @brief Swaps everything but the live set, which `set_live` keeps while the
  ///        elements are swapped.
  void swap_chains(chained_index& other) noexcept {
    tags::swap_tags(other);
    std::swap(heads_, other.heads_);
    std::swap(next_, other.next_);
    std::swap(freed_, other.freed_);
    std::swap(used_, other.used_);
  }

 private:
  static constexpr size_type bucket_of(size_type hash) noexcept { return hash & (bucket_count - 1U); }
  // With one slot there is one link. Said outright, because GCC cannot see that
  // and warns about the slot after it (-Warray-bounds).
  link& next_of([[maybe_unused]] size_type slot) noexcept {
    if constexpr (slot_count == 1) {
      return next_[0];
    } else {
      return next_[slot];
    }
  }
  const link& next_of([[maybe_unused]] size_type slot) const noexcept {
    if constexpr (slot_count == 1) {
      return next_[0];
    } else {
      return next_[slot];
    }
  }
  static constexpr link link_for(size_type slot) noexcept { return static_cast<link>(slot + 1U); }

  // At capacity 0 the one slot counts as used, so unused_slot aborts without a
  // check of its own. A check of the constant Capacity there would make MSVC
  // report the code after it as unreachable (C4702).
  static constexpr link_rep first_unused = Capacity == 0 ? 1 : 0;

  live_set live_{};
  link heads_[bucket_count] = {};
  // For a live slot the next one in its chain; for a freed slot the next freed one.
  link next_[slot_count] = {};
  link freed_ = link::none;
  // Slots from here on were never used, so an empty index needs no list built.
  link_rep used_ = first_unused;
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
