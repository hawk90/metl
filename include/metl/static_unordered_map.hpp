#pragma once

/// @file
/// @brief Progress guarantees for `metl::static_unordered_map` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `find`, `find_value`, `contains` | wait-free, bounded by `bucket_count` probes |
///   | new key, incl. `operator[]` | wait-free, `bucket_count` probes **plus, at times, a rebuild** |
///   | `erase` | wait-free, bounded by `bucket_count` probes; moves nothing |
///   | `erase(iterator)` | wait-free, bounded by `bucket_count`; moves nothing |
///   | `erase_if` | wait-free, bounded by `bucket_count`; moves nothing |
///   | `clear`, iteration, destructor | wait-free, bounded by `bucket_count` |
///   | `swap` | wait-free, bounded by `bucket_count`; no hashing |
///   | copy, move (construct and assign) | wait-free, one insert of <= `bucket_count` probes per element |
///
/// Open addressing with linear probing: the worst case is a probe run the length of
/// the table, and `bucket_count` is a power of two fixed at compile time. Copy and
/// move scan the source's `bucket_count` slots and re-insert each element into a
/// table with no tombstones, so they never trigger a rebuild.
///
/// That bound is the loop, not a consequence of good behaviour: the probe loop
/// counts to `bucket_count` and stops. It holds no matter how the table has been
/// used, and nothing below is needed to make it true. In particular the reclaim
/// below does not keep the worst case from growing -- it never could grow -- so
/// the guarantee is not contingent on that optimisation.
///
/// What the reclaim actually protects is the TYPICAL cost under churn. Erasure
/// leaves a tombstone, because clearing the slot would break the probe chain
/// running through it. A tombstone does not end a negative lookup -- only an empty
/// slot does -- so a table that only ever accumulated them would answer "not
/// present" by walking further and further, until every miss cost the full
/// `bucket_count`. Still bounded; steadily worse. So once tombstones pass one
/// eighth of the table, the next insertion of a new key runs `rehash_in_place`
/// first, which rebuilds the table without allocating, and misses go back to
/// stopping early.
///
/// The price is on inserting a new key, and it is why that row is split above.
/// Most inserts are a probe run. The one that finds the threshold crossed also
/// move-constructs every live element -- up to `Capacity` of them, plus the
/// probing to re-place each. That rebuild is bounded (it visits each slot once,
/// and its inner carry loop terminates because every iteration turns one more
/// slot permanently occupied), but it is a latency spike on an operation that is
/// otherwise cheap, and a caller with a deadline on insertion needs to know it
/// exists.
///
/// @par Element moves during the rebuild
/// The rebuild relocates every element in place, which cannot be undone half
/// way. It therefore runs only when the element's move cannot throw; for any
/// other type the tombstones are simply never reclaimed -- lookups stay bounded
/// by `bucket_count` probes, only misses get slower under churn. The key is
/// const, so moving an element copies its key: a key whose copy can throw,
/// such as one that allocates (`std::string`), never has its tombstones
/// reclaimed. A hasher that
/// throws during the rebuild empties the table and propagates.
///
/// @par Destructors that use the map
/// The rebuild and `swap` relocate elements: each is built in its new slot, then
/// the original is destroyed. The key is const, so it is always copied, and so is
/// a `T` without a move constructor. The original of a copy is a complete object,
/// and its destructor runs while the table is half way through. **Such a
/// destructor must not use the map, not even to look**: in `swap` it can find a
/// destroyed element or destroy one twice, and in a rebuild the elements not yet
/// placed are missing (#820). `erase`, `erase_if` and `clear` relocate nothing,
/// so there a destructor may look up and erase, but not insert.
///
/// @par Iterator invalidation
/// The open-addressing rule (`absl::flat_hash_map`, `boost::unordered_flat_map`):
/// **`erase` invalidates only iterators, pointers and references to the erased
/// element**, so the erase-while-iterating loop (`auto k = it->key; ++it;
/// m.erase(k);`) visits every element. **Inserting a new key may invalidate all
/// iterators, pointers and references**, because that is where the rebuild runs
/// -- unlike node-based `std::unordered_map`, a pointer from `find_value` does
/// not survive it.
/// Assigning to an existing key and lookups invalidate nothing. The rebuild never
/// runs inside `erase`, because there it would skip elements during iteration.
///
/// @par Iterator comparison
/// Iterators into two different containers compare unequal, as pointers into
/// two arrays do. The standard leaves that comparison undefined; here it is
/// defined, and an iterator never equals one of another container's.
///
/// `tests/containers/unordered_reclaim_test.cpp` holds the reclaim to that: it
/// counts moves of a key type through an insert, which is one unless a rebuild
/// fired -- and through an erase, which must always be zero. Without it the
/// reclaim could be deleted and nothing would notice -- the type stays correct,
/// only slower, which no other test or fuzz harness can see.
///
/// @par Memory footprint -- read this before picking a capacity
/// `bucket_count` is `bit_ceil(Capacity * 2)`, so the table always holds at
/// least **twice** the capacity you asked for, and every bucket carries two
/// state bits alongside its slot. `static_unordered_map<uint32_t, uint64_t, 256>`
/// is **8344 bytes** on a 64-bit host against the 3072 bytes of key-and-value it
/// stores: 2.72x. The multiplier never drops below about 2.7x, and there is a
/// cliff -- `bit_ceil` means capacity 128 gets 256 buckets and capacity **129
/// gets 512**, so one more element costs 4160 more bytes. **Pick a capacity at or just under a
/// power of two.** `docs/CHOOSING.md` has the table and the comparison with
/// `flat_map` (a flat 1.34x, no cliff); `tests/core/ram_footprint_test.cpp`
/// asserts these numbers so the prose cannot drift away from the layout.
///
/// The elements live inline, so this is a real 8344-byte object: as a local it
/// is an 8344-byte stack frame, and METL cannot tell you whether that fit. The
/// recoverable API answers "is the container full", never "did the frame fit".
/// Prefer static storage, or a member of something already in static storage.
///
/// Two bounds this header does not own: `Hash` and `KeyEqual` are called on the
/// probe path, so an unbounded hash or comparison makes every operation above
/// unbounded with it.
///
/// Single-threaded: this type does not synchronise.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/at_slot.hpp"
#include "metl/detail/bitset.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/detail/copy_move_gate.hpp"
#include "metl/detail/direct_init.hpp"
#include "metl/detail/ebo_pair.hpp"
#include "metl/detail/functor_move.hpp"
#include "metl/detail/nothrow_call.hpp"
#include "metl/detail/transparent.hpp"
#include "metl/hash.hpp"
#include "metl/type_traits.hpp"

#include <cstddef>
#include <functional>
#include <new>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Fixed-capacity hash map using open addressing with linear probing.
///
/// Holds up to @c Capacity key/value pairs in place with NO heap allocation; capacity is fixed
/// at compile time. The bucket table is a power of two sized so probing uses a mask instead of
/// modulo; erased slots leave tombstones. Iteration order is unspecified. Not thread-safe.
///
/// @par Exceptions with GCC 9
/// If constructing the mapped value of a new element throws, GCC 9 does not
/// destroy the key built just before it (GCC PR 66139, fixed in GCC 10), so
/// whatever that key owns leaks (#805). The map itself stays as it was. A key
/// that owns nothing, a build without exceptions and every other supported
/// compiler are not affected.
///
/// @tparam Key Key type.
/// @tparam T Mapped value type.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
/// @tparam Hash Hash functor for keys (a transparent hasher plus transparent @c KeyEqual enables
///         heterogeneous lookup).
/// @tparam KeyEqual Equality comparator for keys.
template <typename Key,
          typename T,
          std::size_t Capacity,
          typename Hash = std::hash<Key>,
          typename KeyEqual = std::equal_to<Key>>
// The copy and move operations are the gated ones below, which clang-tidy does not
// recognize as such (detail/copy_move_gate.hpp).
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class static_unordered_map
    : detail::no_implicit_copy_move<static_unordered_map<Key, T, Capacity, Hash, KeyEqual>> {
  static_assert(std::is_object_v<Key> && !std::is_array_v<Key>, METL_DETAIL_OBJECT_TYPE_MESSAGE);
  static_assert(std::is_object_v<T> && !std::is_array_v<T>, METL_DETAIL_OBJECT_TYPE_MESSAGE);
  static_assert(std::is_copy_constructible_v<Key>,
                "static_unordered_map<Key, T>: Key must be copy constructible; the key is const, so "
                "relocating an element copies it");

 public:
  // The key is const, as std::unordered_map's is: writing it in place would
  // leave the element in the wrong bucket, and a later lookup would miss it
  // (#722). A relocated element copies its key: `const Key&&` binds to the
  // copy constructor.
  // Padded for an over-aligned T (C4324 on MSVC, #784).
  METL_DETAIL_PADDING_OK_BEGIN
  struct value_type {
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members): const is the contract above
    const Key key;
    T value;
  };
  METL_DETAIL_PADDING_OK_END

  using key_type = Key;
  using mapped_type = T;
  using size_type = std::size_t;
  using reference = value_type&;
  using const_reference = const value_type&;

  /// @brief Number of hash buckets (always a power of two, >= 2*Capacity).
  /// @note Computed from @c Capacity so probing can use `index & (bucket_count - 1)` instead of
  ///       modulo. This is the table size, larger than @c Capacity (the element ceiling).
  static constexpr size_type bucket_count = detail::compute_bucket_count(Capacity);
  static_assert((bucket_count & (bucket_count - 1)) == 0, "bucket_count must be a power of two");

 private:
  static constexpr size_type npos = static_cast<size_type>(-1);

  // Declared ahead of the noexcept-specifiers that name them: GCC 10 and
  // older do not look ahead in the class there.
  // Lookups call the hasher and the key equality; they are noexcept exactly
  // when neither can throw (see detail/nothrow_call.hpp).
  template <typename K>
  static constexpr bool lookup_cannot_throw =
      detail::nothrow_unary_call_v<const Hash, const K&> &&
      detail::nothrow_binary_call_v<const KeyEqual, const key_type&, const K&>;
  static constexpr bool hash_cannot_throw = detail::nothrow_unary_call_v<const Hash, const key_type&>;
  // swap relocates every element: a const key cannot be swapped in place.
  static constexpr bool swap_cannot_throw = std::is_nothrow_move_constructible_v<value_type> &&
                                            std::is_nothrow_swappable_v<Hash> &&
                                            std::is_nothrow_swappable_v<KeyEqual>;

  enum class slot_state : unsigned char {
    empty = 0,
    occupied = 1,
    tombstone = 2,
  };

 public:
  /// @brief Forward iterator over occupied slots (skips empty and tombstone slots).
  class iterator {
   public:
    using difference_type = std::ptrdiff_t;
    using value_type = static_unordered_map::value_type;
    using pointer = value_type*;
    using reference = value_type&;
    using iterator_category = std::forward_iterator_tag;

    iterator() noexcept : map_(nullptr), index_(0) {}

    reference operator*() const noexcept { return *map_->slot_value(index_); }
    pointer operator->() const noexcept { return detail::addressof(**this); }

    iterator& operator++() noexcept {
      ++index_;
      skip_to_occupied();
      return *this;
    }

    iterator operator++(int) noexcept {
      iterator copy(*this);
      ++(*this);
      return copy;
    }

    friend bool operator==(const iterator& lhs, const iterator& rhs) noexcept {
      return lhs.map_ == rhs.map_ && lhs.index_ == rhs.index_;
    }

    friend bool operator!=(const iterator& lhs, const iterator& rhs) noexcept { return !(lhs == rhs); }

   private:
    friend class static_unordered_map;

    iterator(static_unordered_map* map, size_type index) noexcept : map_(map), index_(index) {
      skip_to_occupied();
    }
    // At a slot already known to be occupied, or at the end: no scan.
    iterator(static_unordered_map* map, size_type index, detail::at_slot_t) noexcept
        : map_(map), index_(index) {}

    void skip_to_occupied() noexcept {
      if (map_ == nullptr) {
        return;
      }

      index_ = map_->occupied_.find_next_set(index_);
    }

    static_unordered_map* map_;
    size_type index_;
  };

  /// @brief Const forward iterator over occupied slots (skips empty and tombstone slots).
  class const_iterator {
   public:
    using difference_type = std::ptrdiff_t;
    using value_type = static_unordered_map::value_type;
    using pointer = const value_type*;
    using reference = const value_type&;
    using iterator_category = std::forward_iterator_tag;

    const_iterator() noexcept : map_(nullptr), index_(0) {}
    const_iterator(iterator other) noexcept : map_(other.map_), index_(other.index_) {}

    reference operator*() const noexcept { return *map_->slot_value(index_); }
    pointer operator->() const noexcept { return detail::addressof(**this); }

    const_iterator& operator++() noexcept {
      ++index_;
      skip_to_occupied();
      return *this;
    }

    const_iterator operator++(int) noexcept {
      const_iterator copy(*this);
      ++(*this);
      return copy;
    }

    friend bool operator==(const const_iterator& lhs, const const_iterator& rhs) noexcept {
      return lhs.map_ == rhs.map_ && lhs.index_ == rhs.index_;
    }

    friend bool operator!=(const const_iterator& lhs, const const_iterator& rhs) noexcept {
      return !(lhs == rhs);
    }

   private:
    friend class static_unordered_map;

    const_iterator(const static_unordered_map* map, size_type index) noexcept : map_(map), index_(index) {
      skip_to_occupied();
    }
    // At a slot already known to be occupied, or at the end: no scan.
    const_iterator(const static_unordered_map* map, size_type index, detail::at_slot_t) noexcept
        : map_(map), index_(index) {}

    void skip_to_occupied() noexcept {
      if (map_ == nullptr) {
        return;
      }

      index_ = map_->occupied_.find_next_set(index_);
    }

    const static_unordered_map* map_;
    size_type index_;
  };

  /// @brief Construct an empty map with all slots marked empty.
  /// @note noexcept exactly when default-constructing `Hash` and `KeyEqual` is.
  /// Constant-initialized at namespace scope since C++20 (see
  /// detail/constant_init.hpp): an empty slot's state is 0, so the constant
  /// image is all zeros and lands in `.bss`. A local one clears its two state
  /// bitsets (`bucket_count` bits each) at run time, and nothing in the slots.
  constexpr static_unordered_map() noexcept(std::is_nothrow_default_constructible_v<Hash> &&
                                            std::is_nothrow_default_constructible_v<KeyEqual>)
      : key_equal_size_(detail::value_initialized_functor_t{}, size_type{0}),
        hash_tombstones_(detail::value_initialized_functor_t{}, size_type{0}) {
    if (detail::in_constant_evaluation()) {
      detail::zero_for_constant_init(storage_);
    }
    initialize_states();
  }

  /// @brief Copy-construct, re-inserting every element from @p other.
  // Element-inserting constructors delegate to an empty constructor first.
  // Once it returns the object is fully constructed, so if copying or moving
  // an element throws part-way, the destructor runs and destroys exactly the
  // elements already inserted; nothing leaks.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  static_unordered_map(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_constructible_v<Hash> &&
                              std::is_copy_constructible_v<KeyEqual>,
                          const static_unordered_map&,
                          0> other)
      : static_unordered_map(
            empty_with{}, other.hash_tombstones_.functor(), other.key_equal_size_.functor()) {
    for (const auto& item : other) {
      emplace(item.key, item.value);
    }
  }

  /// @brief Move-construct, moving elements out of @p other and leaving it valid but
  ///        unspecified.
  /// @note The hasher and key-equal are copied, not moved, so @p other keeps working ones
  ///       and stays usable (#691); a move-only one is moved. Every pointer into @p other
  ///       is invalidated.
  //
  // The elements are re-inserted, which runs the hasher and key comparison, and
  // the Hash and KeyEqual are copied first, so the move is noexcept only when all
  // of those are (a throw from one used to end in std::terminate).
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  static_unordered_map(
      detail::gated_param<std::is_move_constructible_v<value_type> &&
                              detail::functor_move_constructible_v<Hash> &&
                              detail::functor_move_constructible_v<KeyEqual>,
                          static_unordered_map&&,
                          1> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                             lookup_cannot_throw<key_type> &&
                                             detail::functor_nothrow_move_constructible_v<Hash> &&
                                             detail::functor_nothrow_move_constructible_v<KeyEqual>)
      : static_unordered_map(empty_with{},
                             detail::functor_move_source(other.hash_tombstones_.functor()),
                             detail::functor_move_source(other.key_equal_size_.functor())) {
    for (auto& item : other) {
      emplace(item.key, static_cast<T&&>(item.value));
    }
    other.clear();
  }

  /// @brief Destroy all contained elements.
  ~static_unordered_map() { clear(); }

  /// @brief Copy-assign from @p other (self-assignment safe).
  static_unordered_map& operator=(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_assignable_v<Hash> &&
                              std::is_copy_assignable_v<KeyEqual>,
                          const static_unordered_map&,
                          2> other) {
    if (this == &other) {
      return *this;
    }

    clear();
    hash_tombstones_.functor() = other.hash_tombstones_.functor();
    key_equal_size_.functor() = other.key_equal_size_.functor();
    for (const auto& item : other) {
      emplace(item.key, item.value);
    }
    return *this;
  }

  /// @brief Move-assign from @p other, leaving it valid but unspecified
  ///        (self-assignment safe).
  /// @note The hasher and key-equal are copied, not moved, as in the move constructor
  ///       (#691). Every pointer into @p other is invalidated.
  static_unordered_map& operator=(
      detail::gated_param<std::is_move_constructible_v<value_type> &&
                              detail::functor_move_assignable_v<Hash> &&
                              detail::functor_move_assignable_v<KeyEqual>,
                          static_unordered_map&&,
                          3> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                             detail::functor_nothrow_move_assignable_v<Hash> &&
                                             detail::functor_nothrow_move_assignable_v<KeyEqual> &&
                                             lookup_cannot_throw<key_type>) {
    if (this == &other) {
      return *this;
    }

    clear();
    hash_tombstones_.functor() = detail::functor_move_assign_source(other.hash_tombstones_.functor());
    key_equal_size_.functor() = detail::functor_move_assign_source(other.key_equal_size_.functor());
    for (auto& item : other) {
      emplace(item.key, static_cast<T&&>(item.value));
    }
    other.clear();
    return *this;
  }

  /// @brief Iterator to the first occupied slot (iteration order is unspecified).
  METL_NODISCARD iterator begin() noexcept { return iterator(this, 0); }
  METL_NODISCARD const_iterator begin() const noexcept { return const_iterator(this, 0); }
  METL_NODISCARD const_iterator cbegin() const noexcept { return const_iterator(this, 0); }

  /// @brief Past-the-end iterator.
  METL_NODISCARD iterator end() noexcept { return iterator(this, bucket_count, detail::at_slot); }
  METL_NODISCARD const_iterator end() const noexcept {
    return const_iterator(this, bucket_count, detail::at_slot);
  }
  METL_NODISCARD const_iterator cend() const noexcept {
    return const_iterator(this, bucket_count, detail::at_slot);
  }

  /// @brief True if the map holds no elements.
  METL_NODISCARD bool empty() const noexcept { return key_equal_size_.value == 0; }
  /// @brief True if the map has reached its fixed capacity.
  METL_NODISCARD bool full() const noexcept { return key_equal_size_.value == Capacity; }
  /// @brief Current number of elements.
  METL_NODISCARD size_type size() const noexcept { return key_equal_size_.value; }
  /// @brief Fixed maximum number of elements (the compile-time @c Capacity).
  METL_NODISCARD size_type capacity() const noexcept { return Capacity; }

  /// @brief True if an element with the given key is present.
  METL_NODISCARD bool contains(const key_type& key) const noexcept(lookup_cannot_throw<key_type>) {
    return find_existing_index(key) != npos;
  }

  /// @brief Pointer to the mapped value for @p key, or @c nullptr if absent.
  /// @note `find` returns an iterator, as std does; use this where only the
  ///       value matters. Its caller compares with @c nullptr, where `find`'s
  ///       compares with `end()` (#162). The pointer is invalidated when an
  ///       iterator would be (see the file comment).
  METL_NODISCARD mapped_type* find_value(const key_type& key) noexcept(lookup_cannot_throw<key_type>) {
    const size_type index = find_existing_index(key);
    return index == npos ? nullptr : detail::addressof(slot_value(index)->value);
  }

  METL_NODISCARD const mapped_type* find_value(const key_type& key) const
      noexcept(lookup_cannot_throw<key_type>) {
    const size_type index = find_existing_index(key);
    return index == npos ? nullptr : detail::addressof(slot_value(index)->value);
  }

  /// @brief Iterator to the element whose key is @p key, or end().
  METL_NODISCARD iterator find(const key_type& key) noexcept(lookup_cannot_throw<key_type>) {
    const size_type index = find_existing_index(key);
    return iterator(this, index == npos ? bucket_count : index, detail::at_slot);
  }

  METL_NODISCARD const_iterator find(const key_type& key) const noexcept(lookup_cannot_throw<key_type>) {
    const size_type index = find_existing_index(key);
    return const_iterator(this, index == npos ? bucket_count : index, detail::at_slot);
  }

  // ---- Heterogeneous lookup overloads (enabled when both Hash and KeyEqual are transparent) ----
  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD bool contains(const K& key) const noexcept(lookup_cannot_throw<K>) {
    return find_existing_index(key) != npos;
  }

  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD iterator find(const K& key) noexcept(lookup_cannot_throw<K>) {
    const size_type index = find_existing_index(key);
    return iterator(this, index == npos ? bucket_count : index, detail::at_slot);
  }

  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const_iterator find(const K& key) const noexcept(lookup_cannot_throw<K>) {
    const size_type index = find_existing_index(key);
    return const_iterator(this, index == npos ? bucket_count : index, detail::at_slot);
  }

  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD mapped_type* find_value(const K& key) noexcept(lookup_cannot_throw<K>) {
    const size_type index = find_existing_index(key);
    return index == npos ? nullptr : detail::addressof(slot_value(index)->value);
  }

  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const mapped_type* find_value(const K& key) const noexcept(lookup_cannot_throw<K>) {
    const size_type index = find_existing_index(key);
    return index == npos ? nullptr : detail::addressof(slot_value(index)->value);
  }

  /// @brief Erase one element equal to @p key, for a key of another type.
  /// @return @c true if an element was erased; @c false if none matched.
  /// @note One element, even when the key comparison matches several to @p key, such as
  ///       a prefix. `std` erases all of them and returns how many (#785). To do
  ///       that here: `while (map.erase(key)) {}`, or `metl::erase_if`.
  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type> &&
                                        !std::is_convertible_v<const K&, const_iterator>>>
  bool erase(const K& key) noexcept(lookup_cannot_throw<K>) {
    const size_type index = find_existing_index(key);
    if (index == npos) {
      return false;
    }

    destroy_at(index);
    return true;
  }

  // ---- Modifiers ----

  /// @brief Insert @p key/@p value only if @p key is absent, without overflowing.
  /// @return @c {iterator to the new element, true}; @c {iterator to the element with
  ///         that key, false} if the key is present; @c {end(), false} if the map holds
  ///         @c Capacity elements. A present key is checked first, so a full map still finds it.
  template <typename K,
            typename V,
            typename = std::enable_if_t<std::is_constructible_v<key_type, K&&> &&
                                        std::is_constructible_v<mapped_type, V&&>>>
  METL_NODISCARD std::pair<iterator, bool> try_emplace(K&& key, V&& value) {
    if constexpr (!std::is_same_v<std::decay_t<K>, key_type>) {
      // Convert first, so the position, the duplicate check and the stored
      // key all come from the same value; a narrowing conversion would
      // otherwise store a key that does not belong where the argument put it.
      // Direct-initialised, not cast, so a consumer still gets the conversion
      // warning a narrowing key deserves.
      key_type converted(std::forward<K>(key));
      return try_emplace(static_cast<key_type&&>(converted), std::forward<V>(value));
    } else {
      // locate_insert_index stops at the key when it is present, so one probe
      // sequence answers "present", "where it goes" and, when it finds neither, "full".
      size_type index = npos;
      if (!locate_insert_index(key, &index)) {
        return {end(), false};
      }
      if (state(index) == slot_state::occupied) {
        return {iterator(this, index, detail::at_slot), false};
      }
      // Capacity is the element ceiling; bucket_count is the (larger) table size.
      // Refuse a new key past Capacity even when a free slot is left.
      if (key_equal_size_.value >= Capacity) {
        return {end(), false};
      }
      // construct_at returns the slot the key ended up in, which a rebuild can move.
      index = construct_at(index, std::forward<K>(key), std::forward<V>(value));
      return {iterator(this, index, detail::at_slot), true};
    }
  }

  /// @brief Insert @p key/@p value if @p key is absent.
  /// @return @c {iterator to the new element, true}, or @c {iterator to the element with that
  ///         key, false} if the key is present; the value is not assigned then.
  /// @pre A new key fits; a full map asserts. Use @c try_emplace to handle a full map.
  template <typename K,
            typename V,
            typename = std::enable_if_t<std::is_constructible_v<key_type, K&&> &&
                                        std::is_constructible_v<mapped_type, V&&>>>
  std::pair<iterator, bool> emplace(K&& key, V&& value) {
    const std::pair<iterator, bool> result = try_emplace(std::forward<K>(key), std::forward<V>(value));
    // Hard guard, never stripped: a full map has no element to point at.
    METL_HARDEN(result.first != end());
    return result;
  }

  /// @brief Assign @p value to an existing @p key, or insert the pair if absent.
  /// @return @c {iterator to the new element, true}; @c {iterator to the assigned-to element,
  ///         false}; or @c {end(), false} if a new key does not fit, as @c try_emplace.
  template <typename K, typename V>
  METL_NODISCARD std::pair<iterator, bool> try_insert_or_assign(K&& key, V&& value) {
    if constexpr (!std::is_same_v<std::decay_t<K>, key_type>) {
      // Convert first, so the position, the duplicate check and the stored
      // key all come from the same value; a narrowing conversion would
      // otherwise store a key that does not belong where the argument put it.
      // Direct-initialised, not cast, so a consumer still gets the conversion
      // warning a narrowing key deserves.
      key_type converted(std::forward<K>(key));
      return try_insert_or_assign(static_cast<key_type&&>(converted), std::forward<V>(value));
    } else {
      // locate_insert_index stops at the key when it is present, so one probe
      // sequence answers "present", "where it goes" and, when it finds neither, "full".
      size_type index = npos;
      if (!locate_insert_index(key, &index)) {
        return {end(), false};
      }
      if (state(index) == slot_state::occupied) {
        slot_value(index)->value = std::forward<V>(value);
        return {iterator(this, index, detail::at_slot), false};
      }
      // Capacity is the element ceiling; bucket_count is the (larger) table size.
      // Refuse a new key past Capacity even when a free slot is left.
      if (key_equal_size_.value >= Capacity) {
        return {end(), false};
      }
      // construct_at returns the slot the key ended up in, which a rebuild can move.
      index = construct_at(index, std::forward<K>(key), std::forward<V>(value));
      return {iterator(this, index, detail::at_slot), true};
    }
  }

  /// @brief Assign @p value to an existing @p key, or insert the pair if absent.
  /// @return Reference to the assigned-to or newly inserted element.
  /// @pre A new key fits; a full map asserts. Use @c try_insert_or_assign otherwise.
  template <typename K, typename V>
  reference insert_or_assign(K&& key, V&& value) {
    const std::pair<iterator, bool> result =
        try_insert_or_assign(std::forward<K>(key), std::forward<V>(value));
    // A full map has no slot to read; never stripped.
    METL_HARDEN(result.first != end());
    return *result.first;
  }

  /// @brief Key-based subscript: return the mapped value for @p key, default-constructing and
  ///        inserting it if the key is absent (like @c std::unordered_map::operator[]).
  /// @return Reference to the mapped value.
  /// @pre The map is not full when the key is absent; a violation asserts.
  mapped_type& operator[](const key_type& key) {
    const size_type existing = find_existing_index(key);
    if (existing != npos) {
      return slot_value(existing)->value;
    }

    METL_HARDEN(key_equal_size_.value < Capacity);
    size_type index = npos;
    const bool available = locate_insert_index(key, &index);
    METL_ASSERT(available);
    METL_ASSERT(state(index) != slot_state::occupied);
    index = construct_at(index, key, mapped_type{});
    return slot_value(index)->value;
  }

  /// @brief Key-based subscript (rvalue-key overload); inserts a default value if @p key is absent.
  /// @pre The map is not full when the key is absent; a violation asserts.
  mapped_type& operator[](key_type&& key) {
    const size_type existing = find_existing_index(key);
    if (existing != npos) {
      return slot_value(existing)->value;
    }

    METL_HARDEN(key_equal_size_.value < Capacity);
    size_type index = npos;
    const bool available = locate_insert_index(key, &index);
    METL_ASSERT(available);
    METL_ASSERT(state(index) != slot_state::occupied);
    index = construct_at(index, static_cast<key_type&&>(key), mapped_type{});
    return slot_value(index)->value;
  }

  /// @brief Erase the element with the given key, if present (leaves a tombstone slot).
  /// @return @c true if an element was erased; @c false if the key was not found.
  /// @note `std` returns the count, 0 or 1; `bool` says the same. To count over
  ///       several calls, add to an integer: `auto` deduces `bool` here.
  bool erase(const key_type& key) noexcept(lookup_cannot_throw<key_type>) {
    const size_type index = find_existing_index(key);
    if (index == npos) {
      return false;
    }

    destroy_at(index);
    return true;
  }

  /// @brief Erase the element at @p pos (leaves a tombstone slot).
  /// @return An iterator to the next element in iteration order, or `end()`.
  ///         Other iterators stay valid: erasing never moves an element.
  /// @pre @p pos is a dereferenceable iterator into this map; anything else
  ///      aborts, at every hardening level.
  /// @note Lets a loop erase while it iterates: `it = m.erase(it)` (#313).
  iterator erase(const_iterator pos) noexcept {
    METL_HARDEN(pos.map_ == this && pos.index_ < bucket_count && state(pos.index_) == slot_state::occupied);
    const size_type index = pos.index_;
    destroy_at(index);
    return iterator(this, index + 1);
  }

  /// @copydoc erase(const_iterator)
  iterator erase(iterator pos) noexcept { return erase(const_iterator(pos)); }

  /// @brief Remove all elements and reset every slot to empty (size becomes 0).
  void clear() noexcept {
    // Each slot becomes a tombstone first, as in erase: a destructor may look up
    // or erase the elements still here, and an empty slot would end their probe
    // runs early. The tombstones go once no element is left.
    for (size_type i = 0; i < bucket_count; ++i) {
      if (state(i) == slot_state::occupied) {
        destroy_at(i);
      }
    }
    tombstone_.reset();
    hash_tombstones_.value = 0;
  }

  /// @brief Swaps contents, hashers and key comparisons with @p other, slot by slot.
  ///
  /// Both tables have the same `bucket_count`, so each element keeps its slot and
  /// changes table: elements in a slot both hold are exchanged through a temporary, one in a
  /// slot only one holds is moved across, and empty slots and tombstones are exchanged
  /// as they are. Invalidates every iterator, pointer and reference into either.
  /// @note If an element's move, or the hashers' or key comparisons' swap,
  ///       throws part-way, neither table's probe runs hold any more, so both are
  ///       cleared before the exception propagates.
  void swap(static_unordered_map& other) noexcept(swap_cannot_throw) {
    if (this == &other) {
      return;
    }
#if !METL_NO_EXCEPTIONS
    if constexpr (!swap_cannot_throw) {
      try {
        swap_contents(other);
      } catch (...) {
        // The states say which slots hold an element; size() may not match
        // them yet, and discard() does not read it.
        discard();
        other.discard();
        throw;
      }
      return;
    }
#endif
    swap_contents(other);
  }

 private:
  // Empties the table after a throw left its probe runs broken: every slot
  // marked occupied holds an element. The table is empty before the first
  // destructor runs, for the reason detail/destroy_except.hpp gives.
  void discard() noexcept {
    const auto held = occupied_;
    initialize_states();
    key_equal_size_.value = 0;
    for (size_type i = held.find_next_set(0); i < bucket_count; i = held.find_next_set(i + 1)) {
      slot_value(i)->~value_type();
    }
  }

  // The body of swap, without its clear-both-on-throw.
  void swap_contents(static_unordered_map& other) noexcept(swap_cannot_throw) {
    using std::swap;
    swap(hash_tombstones_.functor(), other.hash_tombstones_.functor());
    swap(key_equal_size_.functor(), other.key_equal_size_.functor());
    for (size_type i = 0; i < bucket_count; ++i) {
      const bool mine = state(i) == slot_state::occupied;
      const bool theirs = other.state(i) == slot_state::occupied;
      if (mine && theirs) {
        // Relocated through a local. When a move can throw, each slot is
        // marked empty while it holds no element, so a throw leaves swap's
        // clear exactly the live ones; when none can, both stay occupied.
        value_type held(static_cast<value_type&&>(*slot_value(i)));
        slot_value(i)->~value_type();
        if constexpr (!swap_cannot_throw) {
          set_state(i, slot_state::empty);
        }
        ::new (storage_.items[i].addr()) value_type(static_cast<value_type&&>(*other.slot_value(i)));
        if constexpr (!swap_cannot_throw) {
          set_state(i, slot_state::occupied);
        }
        other.slot_value(i)->~value_type();
        if constexpr (!swap_cannot_throw) {
          other.set_state(i, slot_state::empty);
        }
        ::new (other.storage_.items[i].addr()) value_type(static_cast<value_type&&>(held));
        if constexpr (!swap_cannot_throw) {
          other.set_state(i, slot_state::occupied);
        }
      } else if (mine || theirs) {
        static_unordered_map& from = mine ? *this : other;
        static_unordered_map& to = mine ? other : *this;
        // Built before either state changes, so a throwing move leaves this
        // slot as it was.
        ::new (to.storage_.items[i].addr()) value_type(static_cast<value_type&&>(*from.slot_value(i)));
        from.set_state(i, to.state(i));
        to.set_state(i, slot_state::occupied);
        from.slot_value(i)->~value_type();
      } else {
        const slot_state held = state(i);
        set_state(i, other.state(i));
        other.set_state(i, held);
      }
    }
    swap(key_equal_size_.value, other.key_equal_size_.value);
    swap(hash_tombstones_.value, other.hash_tombstones_.value);
  }

  // The one call in rehash_in_place that can throw: element moves cannot (the
  // rebuild only runs for nothrow-movable elements), the hasher may. When it
  // does, `carry` holds a live element and every slot marked occupied (placed)
  // or tombstone (not yet placed) holds one too; destroy exactly those and empty
  // the table, as a throwing insert elsewhere in the library does, and let the
  // exception propagate.
  size_type bucket_during_rebuild(storage_for<value_type>& carry) noexcept(hash_cannot_throw) {
    if constexpr (hash_cannot_throw) {
      return bucket_index(carry.ptr()->key);
    } else {
#if METL_NO_EXCEPTIONS
      return bucket_index(carry.ptr()->key);
#else
      try {
        return bucket_index(carry.ptr()->key);
      } catch (...) {
        for (size_type i = 0; i < bucket_count; ++i) {
          if (state(i) == slot_state::tombstone) {
            set_state(i, slot_state::occupied);
          }
        }
        discard();
        carry.ptr()->~value_type();
        throw;
      }
#endif
    }
  }
  // The rebuild moves every element in place, and a move that threw half way
  // would leave the table unrecoverable, so it runs only for nothrow-movable
  // elements. rehash_in_place is noexcept(hash_cannot_throw): a throwing hasher
  // empties the table and propagates (bucket_during_rebuild). The hasher is not part
  // of the condition -- requiring `noexcept` on it would silently switch the
  // reclaim off for every ordinary hasher that merely omits the keyword.
  static constexpr bool rebuild_cannot_throw = std::is_nothrow_move_constructible_v<value_type>;
  // Empty table with the given hasher and key-equal; the copy and move
  // constructors delegate here.
  struct empty_with {};
  template <typename H, typename E>
  static_unordered_map(empty_with, H&& hasher, E&& key_equal) noexcept(
      std::is_nothrow_constructible_v<Hash, H&&> && std::is_nothrow_constructible_v<KeyEqual, E&&>)
      : key_equal_size_(std::forward<E>(key_equal), size_type{0}),
        hash_tombstones_(std::forward<H>(hasher), size_type{0}) {
    initialize_states();
  }

  constexpr void initialize_states() noexcept {
    occupied_.reset();
    tombstone_.reset();
    hash_tombstones_.value = 0;
  }

  slot_state state(size_type index) const noexcept {
    if (occupied_.test(index)) {
      return slot_state::occupied;
    }
    return tombstone_.test(index) ? slot_state::tombstone : slot_state::empty;
  }
  void set_state(size_type index, slot_state next) noexcept {
    if (next == slot_state::occupied) {
      occupied_.set(index);
    } else {
      occupied_.reset(index);
    }
    if (next == slot_state::tombstone) {
      tombstone_.set(index);
    } else {
      tombstone_.reset(index);
    }
  }

  value_type* slot_value(size_type index) noexcept { return storage_.items[index].ptr(); }
  const value_type* slot_value(size_type index) const noexcept { return storage_.items[index].ptr(); }

  template <typename K>
  size_type bucket_index(const K& key) const noexcept(lookup_cannot_throw<K>) {
    // Finalize/avalanche the hash so high-entropy bits reach the low bits that the mask keeps.
    // insert and lookup both route through here, so they always agree on the bucket.
    return static_cast<size_type>(detail::hash_mix(detail::hash_key(hash_tombstones_.functor(), key))) &
           (bucket_count - 1);
  }

  template <typename K>
  size_type find_existing_index(const K& key) const noexcept(lookup_cannot_throw<K>) {
    if (Capacity == 0) {
      return npos;
    }

    const size_type start = bucket_index(key);
    for (size_type probe = 0; probe < bucket_count; ++probe) {
      const size_type index = (start + probe) & (bucket_count - 1);
      if (state(index) == slot_state::empty) {
        return npos;
      }
      if (state(index) == slot_state::occupied && key_equal_size_.functor()(slot_value(index)->key, key)) {
        return index;
      }
    }
    return npos;
  }

  template <typename K>
  METL_NODISCARD bool locate_insert_index(const K& key, size_type* index_out) const
      noexcept(lookup_cannot_throw<K>) {
    if (Capacity == 0) {
      return false;
    }

    size_type first_tombstone = npos;
    const size_type start = bucket_index(key);
    for (size_type probe = 0; probe < bucket_count; ++probe) {
      const size_type index = (start + probe) & (bucket_count - 1);
      if (state(index) == slot_state::empty) {
        *index_out = first_tombstone != npos ? first_tombstone : index;
        return true;
      }

      if (state(index) == slot_state::tombstone) {
        if (first_tombstone == npos) {
          first_tombstone = index;
        }
        continue;
      }

      if (key_equal_size_.functor()(slot_value(index)->key, key)) {
        *index_out = index;
        return true;
      }
    }

    if (first_tombstone != npos) {
      *index_out = first_tombstone;
      return true;
    }

    return false;
  }

  /// Places a new element at `index` (from locate_insert_index) and returns the
  /// slot it ended up in. That is `index` unless the tombstone reclaim runs
  /// first: it runs here, on insertion of a new key, and never on erase, so
  /// erasing never moves another element and iteration survives it.
  /// The rebuild moves elements, and `value` may refer to
  /// one of them, so on that path the new element is built before the rebuild.
  template <typename K, typename V>
  METL_NODISCARD size_type construct_at(size_type index, K&& key, V&& value) {
    // Tombstones past ~1/8 of the table: rebuild before placing the new key, so
    // negative lookups keep stopping early at an empty slot.
    // Compile-time, so a mapped type that cannot move compiles: the rebuild
    // that would move it is never instantiated (#751).
    if constexpr (rebuild_cannot_throw) {
      if (hash_tombstones_.value > bucket_count / 8) {
        value_type entry{std::forward<K>(key), detail::direct_init<T>(std::forward<V>(value))};
        rehash_in_place();
        // The tombstones that triggered the rebuild are empty slots after it,
        // so a slot always exists and no input reaches this guard: it is
        // defence in depth against a rebuild bug, and no test can cover it.
        // `index` is reset so that a failed locate leaves npos; the expression
        // string is shared with place_at's, not a new one in .rodata.
        // (index == npos cannot get this far: locate fails only when there are no
        // tombstones, and then this branch is not taken. place_at guards that.)
        index = npos;
        (void)locate_insert_index(entry.key, &index);
        METL_HARDEN(index < bucket_count);
        ::new (storage_.items[index].addr()) value_type(static_cast<value_type&&>(entry));
        set_state(index, slot_state::occupied);
        ++key_equal_size_.value;
        return index;
      }
    }
    place_at(index, std::forward<K>(key), std::forward<V>(value));
    return index;
  }

  template <typename K, typename V>
  void place_at(size_type index, K&& key, V&& value) {
    // locate_insert_index leaves index == npos only when every bucket is
    // taken. The callers refuse an insert past Capacity with METL_HARDEN
    // (#579), and Capacity is below bucket_count, so no input reaches this
    // guard any more. It stays as defence in depth, like the rebuild path's:
    // a bookkeeping bug must not become a wild construct_at(npos, ...).
    METL_HARDEN(index < bucket_count);
    ::new (storage_.items[index].addr())
        value_type{std::forward<K>(key), detail::direct_init<T>(std::forward<V>(value))};
    // Reusing a tombstone slot reclaims it: keep the tombstone count accurate
    // so the reclamation threshold reflects only live tombstones. Counted after
    // the construction succeeds -- before it, each throwing insert onto the same
    // tombstone decremented again, and the count wrapped.
    if (state(index) == slot_state::tombstone) {
      --hash_tombstones_.value;
    }
    set_state(index, slot_state::occupied);
    ++key_equal_size_.value;
  }

  // The slot leaves the table before its element's destructor runs, so a
  // destructor that erases from this container sees it gone. It must not
  // insert: the slot being destroyed may be the next one handed out.
  void destroy_at(size_type index) noexcept {
    set_state(index, slot_state::tombstone);
    --key_equal_size_.value;
    ++hash_tombstones_.value;
    slot_value(index)->~value_type();
  }

  /// @brief Rebuild the table in place, clearing every tombstone, so misses stop early again.
  ///
  /// Open addressing turns each erase into a tombstone that negative probes must still scan.
  /// Under sustained insert/erase churn these accumulate; once no @c empty slot remains, a
  /// missing-key lookup degrades to a full-table O(bucket_count) scan. This compacts every live
  /// element back to a gap-free probe run and marks all other slots empty, in place and heap-free
  /// (only two @c value_type temporaries on the stack), without changing @c size().
  ///
  /// Live keys are re-placed through the SAME @c bucket_index() (identical avalanche mix), so the
  /// distribution is unchanged. Because the load factor is <= 50% (bucket_count >= 2*Capacity) an
  /// empty/unplaced slot always terminates each probe walk, so the inner loops cannot spin.
  void rehash_in_place() noexcept(hash_cannot_throw) {
    if (Capacity == 0) {
      return;
    }

    // Phase 1: turn real tombstones into empty and mark every live element as
    // "unplaced" by reusing the tombstone state as a transient marker. During
    // the rebuild no genuine tombstones exist, so this reuse is unambiguous.
    tombstone_ = occupied_;
    occupied_.reset();
    hash_tombstones_.value = 0;

    // Phase 2: place each unplaced element at the first slot in its probe run
    // that is not already occupied, cascading through any element it displaces.
    // Every live element is unplaced here, so the marker bits are dense and a
    // test per slot beats find_next_set. Each step knows the slot's state, so it
    // writes only the bit that changes instead of going through set_state.
    storage_for<value_type> carry;
    for (size_type i = 0; i < bucket_count; ++i) {
      if (!tombstone_.test(i)) {
        continue;
      }
      ::new (carry.addr()) value_type(static_cast<value_type&&>(*slot_value(i)));
      slot_value(i)->~value_type();
      tombstone_.reset(i);

      for (;;) {
        size_type target = bucket_during_rebuild(carry);
        while (state(target) == slot_state::occupied) {
          target = (target + 1) & (bucket_count - 1);
        }

        if (state(target) == slot_state::empty) {
          ::new (storage_.items[target].addr()) value_type(static_cast<value_type&&>(carry.ref()));
          carry.ptr()->~value_type();
          occupied_.set(target);
          break;
        }

        // state(target) is an unplaced element: settle carry here and continue
        // placing the element it displaced.
        storage_for<value_type> displaced;
        ::new (displaced.addr()) value_type(static_cast<value_type&&>(*slot_value(target)));
        slot_value(target)->~value_type();
        ::new (storage_.items[target].addr()) value_type(static_cast<value_type&&>(carry.ref()));
        carry.ptr()->~value_type();
        tombstone_.reset(target);
        occupied_.set(target);
        ::new (carry.addr()) value_type(static_cast<value_type&&>(displaced.ref()));
        displaced.ptr()->~value_type();
      }
    }
  }

  detail::slot_array<storage_for<value_type>, bucket_count> storage_;
  // A slot's state in two bits, one per array: occupied, tombstone, or
  // neither (empty). Both zero is empty, so the constant image stays zeros.
  detail::bitset<bucket_count> occupied_{};
  detail::bitset<bucket_count> tombstone_{};
  // Each functor shares a member with a count, so an empty one takes no room
  // (detail/ebo_pair.hpp, #318). Two pairs rather than one class with both
  // functors as bases: MSVC lays out only the first of several empty bases
  // without room.
  detail::ebo_pair<KeyEqual, size_type> key_equal_size_;
  detail::ebo_pair<Hash, size_type> hash_tombstones_;
};

/// @brief Swaps the contents of two static_unordered_maps of the same type and capacity.
/// Declared only when the elements are move constructible and the hasher and
/// the key comparison are swappable, as member swap needs; otherwise
/// `using std::swap; swap(a, b)` still finds std::swap, which moves both whole
/// containers.
template <typename Key,
          typename T,
          std::size_t N,
          typename Hash,
          typename KeyEqual,
          std::enable_if_t<std::is_move_constructible_v<T> && std::is_swappable_v<Hash> &&
                               std::is_swappable_v<KeyEqual>,
                           int> = 0>
inline void swap(static_unordered_map<Key, T, N, Hash, KeyEqual>& a,
                 static_unordered_map<Key, T, N, Hash, KeyEqual>& b) noexcept(noexcept(a.swap(b))) {
  a.swap(b);
}

/// @brief Erases every element of @p map for which @p pred returns true.
/// @return The number of elements erased.
/// @note `pred` must not modify @p map.
template <typename Key, typename T, std::size_t Capacity, typename Hash, typename KeyEqual, typename Pred>
typename static_unordered_map<Key, T, Capacity, Hash, KeyEqual>::size_type erase_if(
    static_unordered_map<Key, T, Capacity, Hash, KeyEqual>& map, Pred pred) {
  typename static_unordered_map<Key, T, Capacity, Hash, KeyEqual>::size_type erased = 0;
  for (auto it = map.begin(); it != map.end();) {
    if (pred(*it)) {
      it = map.erase(it);
      ++erased;
    } else {
      ++it;
    }
  }
  return erased;
}

METL_DETAIL_ABI_END
}  // namespace metl
