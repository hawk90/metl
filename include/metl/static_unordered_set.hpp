#pragma once

/// @file
/// @brief Progress guarantees for `metl::static_unordered_set` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `find`, `contains` | wait-free, bounded by `size()` key comparisons |
///   | `emplace`, `try_emplace` (new key) | the same; moves no other element |
///   | `erase` | the same; moves nothing |
///   | `erase(iterator)` | wait-free, one hash and a walk of its chain, no key comparison; moves nothing |
///   | `erase_if` | wait-free, bounded by `Capacity` erases, each as `erase(iterator)` |
///   | `clear`, iteration, destructor | wait-free, bounded by `Capacity` elements |
///   | `swap` | wait-free, bounded by `Capacity`; no hashing |
///   | copy, move (construct and assign) | wait-free, one insert per element |
///
/// The elements sit in an array of `Capacity` slots. Each hash bucket has a chain
/// of the elements that fall into it, linked by small slot numbers
/// (`detail/chained_index.hpp`). There are at least as many buckets as
/// `Capacity`, so with a hash that spreads the keys a chain holds about one
/// element even when the container is full. The bound in the table is for a hash
/// that puts every key in one bucket.
///
/// Erasing unlinks the element and leaves nothing behind. So no operation gets
/// slower the longer the container is used, and no insert ever has to rebuild
/// the table: the cost of an insert is one lookup plus building the element.
///
/// For a key that is not an integer, an enum or a pointer, one byte of each
/// element's hash is kept too and compared before the key. A lookup then rarely
/// compares two different keys.
///
/// @par Constructors and destructors that use the set
/// The rule for every container is in docs/CHOOSING.md, "What an element may do
/// while a container works on it". A constructor of the new element that inserts
/// into the set aborts at every hardening level (#839).
///
/// `erase`, `erase_if` and `clear` take an element out before its destructor runs,
/// so there a destructor may look up and erase, but not insert. `swap` relocates
/// an element whose slot is free in the other set: it is moved to its new
/// slot, then the original is destroyed. A `Key` without a move constructor is
/// copied instead, so the original is a complete object, and its destructor runs
/// while both sets are half way through. **In `swap` such a destructor must not
/// use either set** (#820).
///
/// @par Iterator invalidation
/// **Inserting invalidates nothing. `erase` invalidates only iterators, pointers
/// and references to the erased element.** No element moves while it is in the
/// container, as in `std::unordered_set`, so the erase-while-iterating loop visits
/// every element. An element inserted while iterating may or may not be visited.
/// Assignment, `clear` and `swap` invalidate everything.
///
/// @par Iterator comparison
/// Iterators into two different containers compare unequal, as pointers into
/// two arrays do. The standard leaves that comparison undefined; here it is
/// defined, and an iterator never equals one of another container's.
///
/// @par Memory footprint
/// `Capacity` elements, plus for each element a link, a live bit and, for a key
/// that is not an integer, an enum or a pointer, a hash byte, plus a link per bucket.
/// A link is one byte up to capacity 255, two up to 65535, then four. The bucket
/// count is `Capacity` rounded up to a power of two, so only the links jump
/// there, not the elements. On a 32-bit target 128 elements of `uint32_t` take 792
/// bytes, 512 of them the elements. For keys that are small numbers a
/// `metl::bitset` over the whole range is smaller and faster: 32 bytes for every
/// `uint8_t`.
///
/// The elements live inline, so a local one is a stack frame of that size, and
/// METL cannot tell you whether that fit: the recoverable API answers "is the
/// container full", never "did the frame fit". Prefer static storage, or a member
/// of something already in static storage.
///
/// Two bounds this header does not own: `Hash` and `KeyEqual` are called by every
/// lookup, so an unbounded hash or comparison makes every operation above
/// unbounded with it. `Hash` must give equal keys equal hashes, each time it is
/// asked; a hasher that does not makes lookups miss, and `erase(iterator)` aborts.
///
/// Single-threaded: this type does not synchronise.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/at_slot.hpp"
#include "metl/detail/chained_index.hpp"
#include "metl/detail/chained_table.hpp"
#include "metl/detail/copy_move_gate.hpp"
#include "metl/detail/destroy_layer.hpp"
#include "metl/detail/ebo_pair.hpp"
#include "metl/detail/functor_move.hpp"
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

/// @brief Fixed-capacity set of unique keys with chained buckets.
///
/// Holds up to @c Capacity keys in place with NO heap allocation; capacity is fixed at compile
/// time. An element stays in its slot until it is erased. Iteration order is unspecified.
/// Not thread-safe.
///
/// @tparam Key Element/key type.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
/// @tparam Hash Hash functor for keys (a transparent hasher plus transparent @c KeyEqual enables
///         heterogeneous lookup).
/// @tparam KeyEqual Equality comparator for keys.
template <typename Key,
          std::size_t Capacity,
          typename Hash = std::hash<Key>,
          typename KeyEqual = std::equal_to<Key>>
// The copy and move operations are the gated ones below, which clang-tidy does not
// recognize as such (detail/copy_move_gate.hpp).
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class static_unordered_set
    : detail::no_implicit_copy_move<static_unordered_set<Key, Capacity, Hash, KeyEqual>> {
  static_assert(std::is_object_v<Key> && !std::is_array_v<Key>, METL_DETAIL_OBJECT_TYPE_MESSAGE);

 public:
  using key_type = Key;
  using value_type = Key;
  using size_type = std::size_t;
  using reference = value_type&;
  using const_reference = const value_type&;

  /// @brief Number of hash buckets: @c Capacity rounded up to a power of two.
  static constexpr size_type bucket_count = detail::chained_index<Capacity, false>::bucket_count;

 private:
  struct key_of {
    const Key& operator()(const value_type* item) const noexcept { return *item; }
  };
  using table =
      detail::destroy_layer<detail::chained_table<value_type, Key, Capacity, Hash, KeyEqual, key_of>,
                            std::is_trivially_destructible_v<value_type>>;
  using chains = typename table::chains;
  static constexpr size_type npos = chains::npos;
  static constexpr size_type slot_count = chains::slot_count;

  // Declared ahead of the noexcept-specifiers that name them: GCC 10 and
  // older do not look ahead in the class there.
  // Lookups call the hasher and the key equality; they are noexcept exactly
  // when neither can throw (see detail/nothrow_call.hpp).
  template <typename K>
  static constexpr bool lookup_cannot_throw = table::template lookup_cannot_throw<K>;
  // swap swaps the elements in slots both tables hold and relocates the rest.
  static constexpr bool swap_cannot_throw =
      std::is_nothrow_move_constructible_v<value_type> && std::is_nothrow_swappable_v<Key> &&
      std::is_nothrow_swappable_v<Hash> && std::is_nothrow_swappable_v<KeyEqual>;

 public:
  /// @brief Const forward iterator over occupied slots.
  class const_iterator {
   public:
    using difference_type = std::ptrdiff_t;
    using value_type = static_unordered_set::value_type;
    using pointer = const value_type*;
    using reference = const value_type&;
    using iterator_category = std::forward_iterator_tag;

    const_iterator() noexcept : set_(nullptr), index_(0) {}

    reference operator*() const noexcept { return *set_->table_.slot_value(index_); }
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
      return lhs.set_ == rhs.set_ && lhs.index_ == rhs.index_;
    }

    friend bool operator!=(const const_iterator& lhs, const const_iterator& rhs) noexcept {
      return !(lhs == rhs);
    }

   private:
    friend class static_unordered_set;

    const_iterator(const static_unordered_set* set, size_type index) noexcept : set_(set), index_(index) {
      skip_to_occupied();
    }
    // At a slot already known to be occupied, or at the end: no scan.
    const_iterator(const static_unordered_set* set, size_type index, detail::at_slot_t) noexcept
        : set_(set), index_(index) {}

    void skip_to_occupied() noexcept {
      if (set_ == nullptr) {
        return;
      }

      index_ = set_->table_.index().live().find_next_set(index_);
    }

    const static_unordered_set* set_;
    size_type index_;
  };

  /// @brief Elements are read-only, as in std::unordered_set: writing one
  ///        through an iterator would leave it in the wrong bucket, and a later
  ///        lookup would miss it (#722).
  using iterator = const_iterator;

  /// @brief Construct an empty set with no elements.
  /// @note noexcept exactly when default-constructing `Hash` and `KeyEqual` is.
  /// Constant-initialized at namespace scope since C++20 (see
  /// detail/constant_init.hpp): for a non-zero `Capacity` the empty state is all
  /// zeros, so the constant image lands in `.bss`.
  constexpr static_unordered_set() noexcept(std::is_nothrow_default_constructible_v<Hash> &&
                                            std::is_nothrow_default_constructible_v<KeyEqual>)
      : table_(detail::value_initialized_functor_t{}, detail::value_initialized_functor_t{}) {}

  /// @brief Copy-construct, re-inserting every element from @p other.
  // Element-inserting constructors delegate to an empty constructor first.
  // Once it returns the object is fully constructed, so if copying or moving
  // an element throws part-way, the destructor runs and destroys exactly the
  // elements already inserted; nothing leaks.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  static_unordered_set(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_constructible_v<Hash> &&
                              std::is_copy_constructible_v<KeyEqual>,
                          const static_unordered_set&,
                          0> other)
      : static_unordered_set(
            empty_with{}, other.table_.hash_index.functor(), other.table_.key_equal_size.functor()) {
    METL_DETAIL_READS(seen, other.table_)
    for (const auto& item : other) {
      emplace(item);
      METL_DETAIL_READ(seen, other.table_)
    }
  }

  /// @brief Move-construct, moving elements out of @p other and leaving it valid but
  ///        unspecified.
  /// @note The hasher and key-equal are copied, not moved, so @p other keeps working ones
  ///       and stays usable (#691); a move-only one is moved. Every pointer into @p other
  ///       is invalidated.
  /// @note If moving or hashing an element throws, @p other is emptied before the exception
  ///       propagates: some of its elements are already moved from, and those no
  ///       longer sit where their value belongs.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  static_unordered_set(
      detail::gated_param<std::is_move_constructible_v<value_type> &&
                              detail::functor_move_constructible_v<Hash> &&
                              detail::functor_move_constructible_v<KeyEqual>,
                          static_unordered_set&&,
                          1> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                             lookup_cannot_throw<key_type> &&
                                             detail::functor_nothrow_move_constructible_v<Hash> &&
                                             detail::functor_nothrow_move_constructible_v<KeyEqual>)
      : static_unordered_set(empty_with{},
                             detail::functor_move_source(other.table_.hash_index.functor()),
                             detail::functor_move_source(other.table_.key_equal_size.functor())) {
    take_elements_from(other);
  }

  /// @brief Destroy all contained elements; trivial when their destructor is (#271).
  ~static_unordered_set() = default;

  /// @brief Copy-assign from @p other (self-assignment safe).
  static_unordered_set& operator=(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_assignable_v<Hash> &&
                              std::is_copy_assignable_v<KeyEqual>,
                          const static_unordered_set&,
                          2> other) {
    if (this == &other) {
      return *this;
    }

    clear();
    table_.hash_index.functor() = other.table_.hash_index.functor();
    table_.key_equal_size.functor() = other.table_.key_equal_size.functor();
    METL_DETAIL_READS(seen, other.table_)
    for (const auto& item : other) {
      emplace(item);
      METL_DETAIL_READ(seen, other.table_)
    }
    return *this;
  }

  /// @brief Move-assign from @p other, leaving it valid but unspecified
  ///        (self-assignment safe).
  /// @note The hasher and key-equal are copied, not moved, as in the move constructor
  ///       (#691). Every pointer into @p other is invalidated. A throw while the
  ///       elements move empties @p other, as in the move constructor.
  static_unordered_set& operator=(
      detail::gated_param<std::is_move_constructible_v<value_type> &&
                              detail::functor_move_assignable_v<Hash> &&
                              detail::functor_move_assignable_v<KeyEqual>,
                          static_unordered_set&&,
                          3> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                             detail::functor_nothrow_move_assignable_v<Hash> &&
                                             detail::functor_nothrow_move_assignable_v<KeyEqual> &&
                                             lookup_cannot_throw<key_type>) {
    if (this == &other) {
      return *this;
    }

    clear();
    table_.hash_index.functor() = detail::functor_move_assign_source(other.table_.hash_index.functor());
    table_.key_equal_size.functor() =
        detail::functor_move_assign_source(other.table_.key_equal_size.functor());
    take_elements_from(other);
    return *this;
  }

  /// @brief Iterator to the first occupied slot (iteration order is unspecified).
  METL_NODISCARD iterator begin() noexcept { return iterator(this, 0); }
  METL_NODISCARD const_iterator begin() const noexcept { return const_iterator(this, 0); }
  METL_NODISCARD const_iterator cbegin() const noexcept { return const_iterator(this, 0); }

  /// @brief Past-the-end iterator.
  METL_NODISCARD iterator end() noexcept { return iterator(this, slot_count, detail::at_slot); }
  METL_NODISCARD const_iterator end() const noexcept {
    return const_iterator(this, slot_count, detail::at_slot);
  }
  METL_NODISCARD const_iterator cend() const noexcept {
    return const_iterator(this, slot_count, detail::at_slot);
  }

  /// @brief True if the set holds no elements.
  METL_NODISCARD bool empty() const noexcept { return table_.key_equal_size.value == 0; }
  /// @brief True if the set has reached its fixed capacity.
  METL_NODISCARD bool full() const noexcept { return table_.key_equal_size.value == Capacity; }
  /// @brief Current number of elements.
  METL_NODISCARD size_type size() const noexcept { return table_.key_equal_size.value; }
  /// @brief Fixed maximum number of elements (the compile-time @c Capacity).
  METL_NODISCARD size_type capacity() const noexcept { return Capacity; }

  /// @brief True if the given key is present.
  METL_NODISCARD bool contains(const key_type& key) const noexcept(lookup_cannot_throw<key_type>) {
    return table_.find_existing_index(key) != npos;
  }

  /// @brief Iterator to the element whose key is @p key, or end().
  METL_NODISCARD iterator find(const key_type& key) noexcept(lookup_cannot_throw<key_type>) {
    const size_type index = table_.find_existing_index(key);
    return iterator(this, index == npos ? slot_count : index, detail::at_slot);
  }

  METL_NODISCARD const_iterator find(const key_type& key) const noexcept(lookup_cannot_throw<key_type>) {
    const size_type index = table_.find_existing_index(key);
    return const_iterator(this, index == npos ? slot_count : index, detail::at_slot);
  }

  // ---- Heterogeneous lookup overloads ----
  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD bool contains(const K& key) const noexcept(lookup_cannot_throw<K>) {
    return table_.find_existing_index(key) != npos;
  }

  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD iterator find(const K& key) noexcept(lookup_cannot_throw<K>) {
    const size_type index = table_.find_existing_index(key);
    return iterator(this, index == npos ? slot_count : index, detail::at_slot);
  }

  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const_iterator find(const K& key) const noexcept(lookup_cannot_throw<K>) {
    const size_type index = table_.find_existing_index(key);
    return const_iterator(this, index == npos ? slot_count : index, detail::at_slot);
  }

  /// @brief Erase one element equal to @p key, for a key of another type.
  /// @return @c true if an element was erased; @c false if none matched.
  /// @note One element, even when several with @p key's hash compare equal to it.
  ///       `std` erases all of them and returns how many (#785). To erase by
  ///       another rule, such as a prefix, use `metl::erase_if`.
  template <typename K,
            typename = std::enable_if_t<detail::is_transparent_v<Hash, KeyEqual> &&
                                        !std::is_same_v<std::decay_t<K>, key_type> &&
                                        !std::is_convertible_v<const K&, const_iterator>>>
  bool erase(const K& key) noexcept(lookup_cannot_throw<K>) {
    link* const at = table_.find_link(key);
    if (at == nullptr) {
      return false;
    }

    table_.destroy_at(at);
    return true;
  }

  // ---- Modifiers ----

  /// @brief Insert @p key only if it is absent, without overflowing.
  /// @return @c {iterator to the new element, true}; @c {iterator to the equal element, false}
  ///         if the key is present; @c {end(), false} if the set holds @c Capacity elements.
  ///         A present key is checked first, so a full set still finds it.
  template <typename K>
  METL_NODISCARD std::pair<iterator, bool> try_emplace(K&& key) {
    if constexpr (!std::is_same_v<std::decay_t<K>, key_type>) {
      // Convert first, so the position, the duplicate check and the stored
      // key all come from the same value; a narrowing conversion would
      // otherwise store a key that does not belong where the argument put it.
      // Direct-initialised, not cast, so a consumer still gets the conversion
      // warning a narrowing key deserves.
      key_type converted(std::forward<K>(key));
      return try_emplace(static_cast<key_type&&>(converted));
    } else {
      const size_type hash = table_.mixed_hash(key);
      size_type index = table_.find_slot(key, hash);
      if (index != npos) {
        return {iterator(this, index, detail::at_slot), false};
      }
      if (table_.key_equal_size.value >= Capacity) {
        return {end(), false};
      }
      index = construct_new(hash, std::forward<K>(key));
      return {iterator(this, index, detail::at_slot), true};
    }
  }

  /// @brief Insert @p key if it is absent.
  /// @return @c {iterator to the new element, true}, or @c {iterator to the equal element,
  ///         false} if the key is present.
  /// @pre A new key fits; a full set aborts, at every hardening level. Use @c try_emplace otherwise.
  template <typename K>
  std::pair<iterator, bool> emplace(K&& key) {
    const std::pair<iterator, bool> result = try_emplace(std::forward<K>(key));
    // Hard guard, never stripped: a full set has no element to point at.
    METL_HARDEN(result.first != end());
    return result;
  }

  /// @brief Erase the element equal to the given key, if present.
  /// @return @c true if an element was erased; @c false if the key was not found.
  /// @note `std` returns the count, 0 or 1; `bool` says the same. To count over
  ///       several calls, add to an integer: `auto` deduces `bool` here.
  bool erase(const key_type& key) noexcept(lookup_cannot_throw<key_type>) {
    link* const at = table_.find_link(key);
    if (at == nullptr) {
      return false;
    }

    table_.destroy_at(at);
    return true;
  }

  /// @brief Erase the element at @p pos.
  /// @return An iterator to the next element in iteration order, or `end()`.
  ///         Other iterators stay valid: erasing never moves an element.
  /// @pre @p pos is a dereferenceable iterator into this set; anything else
  ///      aborts, at every hardening level.
  /// @note Lets a loop erase while it iterates: `it = s.erase(it)` (#313).
  iterator erase(const_iterator pos) noexcept {
    METL_HARDEN(pos.set_ == this && pos.index_ < slot_count && table_.index().is_live(pos.index_));
    table_.destroy_at(table_.link_to(pos.index_));
    return iterator(this, pos.index_ + 1);
  }

  /// @brief Remove all elements (size becomes 0).
  void clear() noexcept { table_.clear(); }

  /// @brief Swaps contents, hashers and key comparisons with @p other, slot by slot.
  ///
  /// Each element keeps its slot number and changes set: elements in a slot both use are
  /// swapped in place, one in a slot only one uses is moved
  /// across. Invalidates every iterator, pointer and reference into either.
  /// @note If an element's move or swap, or the hashers' or key comparisons' swap,
  ///       throws part-way, both are left empty and the exception propagates.
  void swap(static_unordered_set& other) noexcept(swap_cannot_throw) {
    if (this == &other) {
      return;
    }
#if !METL_NO_EXCEPTIONS
    if constexpr (!swap_cannot_throw) {
      try {
        swap_contents(other);
      } catch (...) {
        // Both are empty before the first destructor runs: one that uses
        // either container finds no half-swapped element.
        const typename chains::live_set mine = table_.forget_all();
        const typename chains::live_set theirs = other.table_.forget_all();
        table_.destroy_slots(mine);
        other.table_.destroy_slots(theirs);
        throw;
      }
      return;
    }
#endif
    swap_contents(other);
  }

 private:
  // Moves every element of `other` in, then empties it. Walks the slots, as the
  // iterators are read-only. The loop is compiled out at Capacity 0: there
  // emplace never returns, and MSVC flags the increment as unreachable (C4702
  // under /W4). The callers' noexcept-specifiers cover what emplace may throw.
  void insert_elements_of(static_unordered_set& other) {
    if constexpr (Capacity != 0) {
      METL_DETAIL_RUNS(code, other.table_, any)
      for (size_type i = other.table_.index().live().find_next_set(0); i < slot_count;
           i = other.table_.index().live().find_next_set(i + 1)) {
        emplace(static_cast<Key&&>(*other.table_.slot_value(i)));
      }
    }
  }

  // Leaves `other` empty, also when a move or the hasher throws part-way: the
  // elements already moved from no longer sit where their value belongs (#802).
  void take_elements_from(static_unordered_set& other) {
#if METL_NO_EXCEPTIONS
    insert_elements_of(other);
#else
    if constexpr (std::is_nothrow_move_constructible_v<value_type> && lookup_cannot_throw<key_type>) {
      insert_elements_of(other);
    } else {
      try {
        insert_elements_of(other);
      } catch (...) {
        other.table_.destroy_slots(other.table_.forget_all());
        throw;
      }
    }
#endif
    other.clear();
  }

  using link = typename chains::link;

  // The body of swap, without its clear-both-on-throw.
  // The slots both use come first. Until those are done each index still
  // describes its own elements, so if a throw ends an element early (swap's
  // temporary, say) and its destructor looks here, it finds live ones only.
  void swap_contents(static_unordered_set& other) noexcept(swap_cannot_throw) {
    using std::swap;
    METL_DETAIL_INSERTS(table_)
    METL_DETAIL_INSERTS(other.table_)
    METL_DETAIL_RUNS(code, table_, any)
    METL_DETAIL_RUNS(other_code, other.table_, any)
    for (size_type i = 0; i < slot_count; ++i) {
      if (table_.index().is_live(i) && other.table_.index().is_live(i)) {
        swap(*table_.slot_value(i), *other.table_.slot_value(i));
      }
    }
    table_.template swap_rest<swap_cannot_throw>(other.table_);
  }

  // An empty container with the given hasher and key-equal; the copy and move
  // constructors delegate here.
  struct empty_with {};
  template <typename H, typename E>
  static_unordered_set(empty_with, H&& hasher, E&& key_equal) noexcept(
      std::is_nothrow_constructible_v<Hash, H&&> && std::is_nothrow_constructible_v<KeyEqual, E&&>)
      : table_(std::forward<E>(key_equal), std::forward<H>(hasher)) {}

  // Builds a new element and links it. It joins the container only once it is
  // built, so a constructor that throws leaves everything as it was.
  // unused_slot aborts an insert past Capacity before anything is built.
  template <typename K>
  METL_NODISCARD size_type construct_new(size_type hash, K&& key) {
    METL_DETAIL_INSERTS(table_)
    const size_type slot = table_.index().unused_slot();
    METL_DETAIL_RUNS(code, table_, any)
    ::new (table_.storage.items[slot].addr()) value_type(std::forward<K>(key));
    // A constructor that inserted took this slot too (#839).
    if constexpr (!std::is_trivially_constructible_v<value_type, K&&>) {
      METL_HARDEN(!table_.index().is_live(slot));
    }
    table_.index().attach(slot, hash);
    ++table_.key_equal_size.value;
    return slot;
  }

  table table_;
};

/// @brief Swaps the contents of two static_unordered_sets of the same type and capacity.
/// Declared only when the elements, the hasher and the key comparison are
/// swappable.
/// Otherwise `using std::swap; swap(a, b)` finds std::swap, but only if the
/// container itself can be move constructed and move assigned.
template <
    typename Key,
    std::size_t N,
    typename Hash,
    typename KeyEqual,
    std::enable_if_t<std::is_swappable_v<Key> && std::is_swappable_v<Hash> && std::is_swappable_v<KeyEqual>,
                     int> = 0>
inline void swap(static_unordered_set<Key, N, Hash, KeyEqual>& a,
                 static_unordered_set<Key, N, Hash, KeyEqual>& b) noexcept(noexcept(a.swap(b))) {
  a.swap(b);
}

/// @brief Erases every element of @p set for which @p pred returns true.
/// @return The number of elements erased.
/// @note `pred` must not modify @p set but may read it: at each call the elements
///       erased so far are gone and the others are found.
template <typename Key, std::size_t Capacity, typename Hash, typename KeyEqual, typename Pred>
typename static_unordered_set<Key, Capacity, Hash, KeyEqual>::size_type erase_if(
    static_unordered_set<Key, Capacity, Hash, KeyEqual>& set, Pred pred) {
  typename static_unordered_set<Key, Capacity, Hash, KeyEqual>::size_type erased = 0;
  for (auto it = set.begin(); it != set.end();) {
    if (pred(*it)) {
      it = set.erase(it);
      ++erased;
    } else {
      ++it;
    }
  }
  return erased;
}

METL_DETAIL_ABI_END
}  // namespace metl
