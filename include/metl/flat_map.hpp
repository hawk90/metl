#pragma once

/// @file
/// @brief Progress guarantees for `metl::flat_map` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `find`, `find_value`, `contains` | wait-free, `floor(log2(Capacity)) + 2` comparisons |
///   | `lower_bound`, `upper_bound` | wait-free, `floor(log2(Capacity)) + 1` comparisons |
///   | `equal_range` | wait-free, `2 * floor(log2(Capacity)) + 2` comparisons |
///   | `try_emplace`, `emplace` | wait-free, bounded by `Capacity + 1` moves |
///   | `try_insert_or_assign`, `insert_or_assign` | wait-free, bounded by `Capacity + 1` moves |
///   | `erase`, `erase(iterator)` | wait-free, bounded by `Capacity` moves |
///   | `erase_if` | wait-free, bounded by `Capacity` erases, each bounded by `Capacity` moves |
///   | `clear`, iteration, destructor | wait-free, bounded by `size()` |
///   | copy and move (construct and assign) | wait-free, `size()` copies or moves, no comparisons |
///   | `swap` | wait-free, bounded by the larger `size()` |
///
/// Storage is one sorted array, so lookup is a binary search and modification
/// shifts the tail to keep it sorted. Both bounds are compile-time known.
///
/// The `+ 2` on `find` is not slack. `lower_bound` over n elements performs
/// `floor(log2(n)) + 1` comparisons, and `find` performs one more to decide
/// whether the position it landed on actually holds the key. `equal_range` is a
/// `lower_bound` followed by an `upper_bound` searched from that position, so it
/// pays the binary search twice. `tests/containers/operation_count_test.cpp`
/// counts `find`'s comparisons and holds them to the first row; it covers no
/// other row.
///
/// Two things this header does not bound, and cannot: `Compare` must itself be
/// bounded -- a comparator that loops on the key makes every operation above
/// inherit that loop -- and so must `Key`'s copy, `T`'s move and both destroy
/// operations, which the shifting runs `size()` times.
///
/// Single-threaded: this type does not synchronise.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/array_storage.hpp"
#include "metl/detail/capacity_storage.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/detail/contiguous_iterator.hpp"
#include "metl/detail/copy_move_gate.hpp"
#include "metl/detail/destroy_except.hpp"
#include "metl/detail/direct_init.hpp"
#include "metl/detail/ebo_pair.hpp"
#include "metl/detail/erase_relocating.hpp"
#include "metl/detail/functor_move.hpp"
#include "metl/detail/in_use.hpp"
#include "metl/detail/nothrow_call.hpp"
#include "metl/detail/transparent.hpp"
#include "metl/type_traits.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <new>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Fixed-capacity associative map kept sorted by key in a flat array.
///
/// Stores up to @c Capacity key/value pairs in place with NO heap allocation; the
/// capacity is fixed at compile time. Elements are held in ascending key order per
/// @c Compare, giving O(log n) lookup via binary search and O(n) insert/erase (shifting).
/// Not thread-safe.
///
/// @par Iterator invalidation
/// The elements are one sorted, contiguous run. Inserting a new key, or erasing
/// one, shifts the elements at and after its position, invalidating iterators,
/// pointers and references to them; those before it stay valid. Assigning to an
/// existing key's value and lookups invalidate nothing; `clear` invalidates
/// all. (`std::flat_map` invalidates everything on insert and erase; this is
/// the narrower rule the storage gives.)
///
/// @par Constructors and destructors that use the map
/// The rule for every container is in docs/CHOOSING.md, "What an element may do
/// while a container works on it". A constructor of the new element that inserts
/// into or erases from the map aborts at every hardening level (#839).
///
/// Inserting, `erase`, `erase_if` and `swap` relocate elements: each is built in
/// its new slot, then the original is destroyed. The key is const, so it is
/// always copied, and so is a `T` without a move constructor. The original of a
/// copy is a complete object, and its destructor runs while the map is half way
/// through. **Such a destructor must not use the map, not even to look**: it can
/// find a destroyed element, and erasing can destroy one twice or stop at
/// METL_HARDEN (#820). A `T` whose move leaves the source with nothing to do is
/// not affected, so a mapped handle may erase itself in its destructor.
///
/// @par Exceptions
/// If moving an element throws while an insert or `erase` moves elements inside
/// the array, the map is left empty, as its order is broken. That includes
/// moving a new element into its slot at the end. A throw before those moves
/// changes nothing.
///
/// @tparam Key Key type used for ordering and lookup.
/// @tparam T Mapped value type.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
/// @tparam Compare Strict-weak-ordering comparator on keys (transparent comparators enable
///         heterogeneous lookup).
///         A `std::less` you specialize for your key must not throw if its `<` is
///         `noexcept`: a lookup would end in `std::terminate` (#834).
template <typename Key, typename T, std::size_t Capacity, typename Compare = std::less<Key>>
// The copy and move operations are the gated ones below, which clang-tidy does not
// recognize as such (detail/copy_move_gate.hpp).
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class flat_map : detail::no_implicit_copy_move<flat_map<Key, T, Capacity, Compare>> {
  static_assert(std::is_object_v<Key> && !std::is_array_v<Key>, METL_DETAIL_OBJECT_TYPE_MESSAGE);
  static_assert(std::is_object_v<T> && !std::is_array_v<T>, METL_DETAIL_OBJECT_TYPE_MESSAGE);
  static_assert(std::is_copy_constructible_v<Key>,
                "flat_map<Key, T>: Key must be copy constructible; the key is const, so relocating an "
                "element copies it");

 public:
  // The key is const, as std::map's is: writing it in place would break the
  // sort order, and a later lookup would miss the element (#722). Elements are
  // relocated by construct-then-destroy, which copies the key: `const Key&&`
  // binds to the copy constructor.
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
  using key_compare = Compare;
  using size_type = std::size_t;
  using difference_type = std::ptrdiff_t;
  using reference = value_type&;
  using const_reference = const value_type&;
  using iterator = detail::contiguous_iterator<value_type, flat_map>;
  using const_iterator = detail::contiguous_iterator<const value_type, flat_map>;

 private:
  // Declared ahead of the noexcept-specifiers that name them: GCC 10 and
  // older do not look ahead in the class there.
  // The lookups call the comparator in both argument orders; they are noexcept
  // exactly when it cannot throw. See detail/nothrow_call.hpp
  // for why std::less is looked through rather than taken at its word.
  template <typename K>
  static constexpr bool compare_cannot_throw =
      detail::nothrow_binary_call_v<const Compare, const K&, const key_type&> &&
      detail::nothrow_binary_call_v<const Compare, const key_type&, const K&>;
  // erase relocates the tail by move construction.
  static constexpr bool relocate_cannot_throw = std::is_nothrow_move_constructible_v<value_type>;
  // swap relocates every element (a const key cannot be swapped in place).
  static constexpr bool swap_cannot_throw =
      std::is_nothrow_move_constructible_v<value_type> && std::is_nothrow_swappable_v<Compare>;

 public:
  /// @brief Construct an empty map with a default-constructed comparator.
  /// Constant-initialized at namespace scope since C++20 (see
  /// detail/constant_init.hpp); a local one stores nothing to the buffer.
  constexpr flat_map() noexcept(std::is_nothrow_default_constructible_v<Compare>)
      : comp_size_(detail::value_initialized_functor_t{}, size_type{0}) {
    detail::zero_for_constant_init(storage_);
  }

  /// @brief Construct an empty map using the given comparator.
  explicit flat_map(const Compare& comp) noexcept(std::is_nothrow_copy_constructible_v<Compare>)
      : comp_size_(comp, size_type{0}) {}

  /// @brief Copy-construct, copying every element from @p other.
  // Element-inserting constructors delegate to the empty constructor first.
  // Once it returns the object is fully constructed, so if copying or moving
  // an element throws part-way, the destructor runs and destroys exactly the
  // elements already inserted; nothing leaks.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  flat_map(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_constructible_v<Compare>,
                          const flat_map&,
                          0> other)
      : flat_map(other.comp_size_.functor()) {
    append_copies_from(other);
  }

  /// @brief Move-construct, moving elements out of @p other and leaving it valid but
  ///        unspecified.
  /// @note The comparator is copied, not moved, so @p other keeps a working one and
  ///       stays usable (#691); a move-only comparator is moved. Every pointer into
  ///       @p other is invalidated.
  /// @note If moving an element throws, @p other keeps all its keys; the values
  ///       moved by then are in their moved-from state.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  flat_map(detail::gated_param<std::is_move_constructible_v<value_type> &&
                                   detail::functor_move_constructible_v<Compare>,
                               flat_map&&,
                               1> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                                  detail::functor_nothrow_move_constructible_v<Compare>)
      : flat_map(adopt_compare{}, detail::functor_move_source(other.comp_size_.functor())) {
    // `other` is already sorted and unique, so its elements are appended in
    // order: no comparison runs, which is what makes the noexcept above true
    // for a comparator that can throw.
    append_sorted_from(other);
    other.clear();
  }

  /// @brief Destroy all contained elements.
  ~flat_map() { clear(); }

  /// @brief Copy-assign from @p other (self-assignment safe).
  flat_map& operator=(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_assignable_v<Compare>,
                          const flat_map&,
                          2> other) {
    if (this == &other) {
      return *this;
    }

    clear();
    comp_size_.functor() = other.comp_size_.functor();
    append_copies_from(other);
    return *this;
  }

  /// @brief Move-assign from @p other, leaving it valid but unspecified
  ///        (self-assignment safe).
  /// @note The comparator is copied, not moved, as in the move constructor (#691).
  ///       Every pointer into @p other is invalidated. A throwing move has the same
  ///       effect on @p other as in the move constructor.
  flat_map& operator=(detail::gated_param<
                      std::is_move_constructible_v<value_type> && detail::functor_move_assignable_v<Compare>,
                      flat_map&&,
                      3> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                         detail::functor_nothrow_move_assignable_v<Compare>) {
    if (this == &other) {
      return *this;
    }

    clear();
    comp_size_.functor() = detail::functor_move_assign_source(other.comp_size_.functor());
    append_sorted_from(other);
    other.clear();
    return *this;
  }

  /// @brief Iterator to the first element (elements are in ascending key order).
  METL_NODISCARD iterator begin() noexcept { return iterator(data()); }
  METL_NODISCARD const_iterator begin() const noexcept { return const_iterator(data()); }
  METL_NODISCARD const_iterator cbegin() const noexcept { return const_iterator(data()); }

  /// @brief Iterator one past the last element.
  METL_NODISCARD iterator end() noexcept { return iterator(data() + comp_size_.value); }
  METL_NODISCARD const_iterator end() const noexcept { return const_iterator(data() + comp_size_.value); }
  METL_NODISCARD const_iterator cend() const noexcept { return const_iterator(data() + comp_size_.value); }

  /// @brief True if the map holds no elements.
  METL_NODISCARD bool empty() const noexcept { return comp_size_.value == 0; }
  /// @brief True if the map has reached its fixed capacity.
  METL_NODISCARD bool full() const noexcept { return comp_size_.value == Capacity; }
  /// @brief Current number of elements.
  METL_NODISCARD size_type size() const noexcept { return comp_size_.value; }
  /// @brief Fixed maximum number of elements (the compile-time @c Capacity).
  METL_NODISCARD size_type capacity() const noexcept { return Capacity; }

  /// @brief Copy of the key comparator.
  METL_NODISCARD Compare key_comp() const noexcept(std::is_nothrow_copy_constructible_v<Compare>) {
    return comp_size_.functor();
  }

  /// @brief Explicit positional accessor: the element at 0-based @p index in sorted order.
  /// @note The only positional accessor. There is no positional @c operator[] or @c at, so a
  ///       subscript cannot be mistaken for a key lookup.
  /// @pre @p index < size(); a violation asserts.
  METL_NODISCARD reference nth(size_type index) noexcept {
    METL_ASSERT(index < comp_size_.value);
    return data()[index];
  }

  METL_NODISCARD const_reference nth(size_type index) const noexcept {
    METL_ASSERT(index < comp_size_.value);
    return data()[index];
  }

  /// @brief Iterator to the first element whose key is not less than @p key.
  METL_NODISCARD iterator lower_bound(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    return iterator_at(lower_bound_index(key));
  }

  METL_NODISCARD const_iterator lower_bound(const key_type& key) const
      noexcept(compare_cannot_throw<key_type>) {
    return iterator_at(lower_bound_index(key));
  }

  /// @brief Iterator to the first element whose key is greater than @p key.
  METL_NODISCARD iterator upper_bound(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    return iterator_at(upper_bound_index(key));
  }

  METL_NODISCARD const_iterator upper_bound(const key_type& key) const
      noexcept(compare_cannot_throw<key_type>) {
    return iterator_at(upper_bound_index(key));
  }

  /// @brief Range [first, last) of elements equal to @p key (empty range if none; keys are unique).
  METL_NODISCARD std::pair<iterator, iterator> equal_range(const key_type& key) noexcept(
      compare_cannot_throw<key_type>) {
    const size_type lo = lower_bound_index(key);
    const size_type hi = upper_bound_index_from(key, lo);
    return {iterator_at(lo), iterator_at(hi)};
  }

  METL_NODISCARD std::pair<const_iterator, const_iterator> equal_range(const key_type& key) const
      noexcept(compare_cannot_throw<key_type>) {
    const size_type lo = lower_bound_index(key);
    const size_type hi = upper_bound_index_from(key, lo);
    return {iterator_at(lo), iterator_at(hi)};
  }

  /// @brief True if an element with the given key is present.
  METL_NODISCARD bool contains(const key_type& key) const noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    return index < comp_size_.value && !precedes(key, data()[index].key);
  }

  /// @brief Pointer to the mapped value for @p key, or @c nullptr if absent.
  /// @note `find` returns an iterator, as std does; use this where only the
  ///       value matters. Its caller compares with @c nullptr, where `find`'s
  ///       compares with `end()`, which must load the size first: 4 to 14
  ///       bytes per call site on Cortex-M (#162).
  METL_NODISCARD mapped_type* find_value(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return detail::addressof(data()[index].value);
    }
    return nullptr;
  }

  METL_NODISCARD const mapped_type* find_value(const key_type& key) const
      noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return detail::addressof(data()[index].value);
    }
    return nullptr;
  }

  /// @brief Iterator to the element whose key is @p key, or end().
  METL_NODISCARD iterator find(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return iterator_at(index);
    }
    return end();
  }

  METL_NODISCARD const_iterator find(const key_type& key) const noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return iterator_at(index);
    }
    return end();
  }

  // ---- Heterogeneous lookup overloads (enabled when Compare is transparent) ----
  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD iterator lower_bound(const K& key) noexcept(compare_cannot_throw<K>) {
    return iterator_at(lower_bound_index(key));
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const_iterator lower_bound(const K& key) const noexcept(compare_cannot_throw<K>) {
    return iterator_at(lower_bound_index(key));
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD iterator upper_bound(const K& key) noexcept(compare_cannot_throw<K>) {
    return iterator_at(upper_bound_index(key));
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const_iterator upper_bound(const K& key) const noexcept(compare_cannot_throw<K>) {
    return iterator_at(upper_bound_index(key));
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD std::pair<iterator, iterator> equal_range(const K& key) noexcept(compare_cannot_throw<K>) {
    const size_type lo = lower_bound_index(key);
    const size_type hi = upper_bound_index_from(key, lo);
    return {iterator_at(lo), iterator_at(hi)};
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD std::pair<const_iterator, const_iterator> equal_range(const K& key) const
      noexcept(compare_cannot_throw<K>) {
    const size_type lo = lower_bound_index(key);
    const size_type hi = upper_bound_index_from(key, lo);
    return {iterator_at(lo), iterator_at(hi)};
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD bool contains(const K& key) const noexcept(compare_cannot_throw<K>) {
    const size_type index = lower_bound_index(key);
    return index < comp_size_.value && !precedes(key, data()[index].key);
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD iterator find(const K& key) noexcept(compare_cannot_throw<K>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return iterator_at(index);
    }
    return end();
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const_iterator find(const K& key) const noexcept(compare_cannot_throw<K>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return iterator_at(index);
    }
    return end();
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD mapped_type* find_value(const K& key) noexcept(compare_cannot_throw<K>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return detail::addressof(data()[index].value);
    }
    return nullptr;
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const mapped_type* find_value(const K& key) const noexcept(compare_cannot_throw<K>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index].key)) {
      return detail::addressof(data()[index].value);
    }
    return nullptr;
  }

  /// @brief Erase one element equivalent to @p key, for a key of another type.
  /// @return @c true if an element was erased; @c false if none matched.
  /// @note One element, even when the comparator matches several to @p key, such as
  ///       a prefix. `std` erases all of them and returns how many (#785). To do
  ///       that here: `while (map.erase(key)) {}`, or `metl::erase_if`.
  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !(std::is_same_v<std::decay_t<K>, key_type> ||
                                          std::is_convertible_v<const K&, const_iterator>)>>
  bool erase(const K& key) noexcept(compare_cannot_throw<K> && relocate_cannot_throw) {
    const size_type index = lower_bound_index(key);
    if (index >= comp_size_.value || precedes(key, data()[index].key)) {
      return false;
    }

    erase_at(index);
    return true;
  }

  /// @brief Insert @p key/@p value only if @p key is absent, without overflowing.
  /// @return @c {iterator to the new element, true}; @c {iterator to the element with
  ///         that key, false} if the key is present; @c {end(), false} if the map is full.
  ///         A present key is checked first, so a full map still finds it.
  /// @note If nothing is inserted, @p value is not moved from; an rvalue key of
  ///       another type may be, as it is converted first.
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
      const size_type index = lower_bound_index(key);
      if (index < comp_size_.value && !precedes(key, data()[index].key)) {
        return {iterator_at(index), false};
      }
      if (!try_insert_at(index, std::forward<K>(key), std::forward<V>(value))) {
        return {end(), false};
      }
      return {iterator_at(index), true};
    }
  }

  /// @brief Insert @p key/@p value if @p key is absent.
  /// @return @c {iterator to the new element, true}, or @c {iterator to the element with that
  ///         key, false} if the key is present; the value is not assigned then.
  /// @pre A new key fits; a full map aborts, at every hardening level. Use @c try_emplace otherwise.
  template <typename K,
            typename V,
            typename = std::enable_if_t<std::is_constructible_v<key_type, K&&> &&
                                        std::is_constructible_v<mapped_type, V&&>>>
  std::pair<iterator, bool> emplace(K&& key, V&& value) {
    const std::pair<iterator, bool> result = try_emplace(std::forward<K>(key), std::forward<V>(value));
    // Hard guard, never stripped: a full map has no element to point at (#580).
    METL_HARDEN(result.first != end());
    return result;
  }

  /// @brief Assign @p value to an existing @p key, or insert the pair if absent.
  /// @return @c {iterator to the new element, true}; @c {iterator to the assigned-to element,
  ///         false}; or @c {end(), false} if a new key does not fit, as @c try_emplace.
  template <typename K, typename V>
  METL_NODISCARD std::pair<iterator, bool> try_insert_or_assign(K&& key, V&& value) {
    if constexpr (!std::is_same_v<std::decay_t<K>, key_type>) {
      key_type converted(std::forward<K>(key));
      return try_insert_or_assign(static_cast<key_type&&>(converted), std::forward<V>(value));
    } else {
      // One search, shared with the insert below (#644).
      const size_type index = lower_bound_index(key);
      if (index < comp_size_.value && !precedes(key, data()[index].key)) {
        METL_DETAIL_INSERTS(*this)
        METL_DETAIL_RUNS(code, *this, any)
        data()[index].value = std::forward<V>(value);
        return {iterator_at(index), false};
      }
      if (!try_insert_at(index, std::forward<K>(key), std::forward<V>(value))) {
        return {end(), false};
      }
      return {iterator_at(index), true};
    }
  }

  /// @brief Assign @p value to an existing @p key, or insert the pair if absent.
  /// @return Reference to the assigned-to or newly inserted element.
  /// @pre A new key fits; a full map aborts, at every hardening level. Use @c try_insert_or_assign otherwise.
  template <typename K, typename V>
  reference insert_or_assign(K&& key, V&& value) {
    const std::pair<iterator, bool> result =
        try_insert_or_assign(std::forward<K>(key), std::forward<V>(value));
    // Same full-map hazard as emplace above (#580).
    METL_HARDEN(result.first != end());
    return *result.first;
  }

  /// @brief Erase the element with the given key, if present.
  /// @return @c true if an element was erased; @c false if the key was not found.
  /// @note `std` returns the count, 0 or 1; `bool` says the same. To count over
  ///       several calls, add to an integer: `auto` deduces `bool` here.
  bool erase(const key_type& key) noexcept(compare_cannot_throw<key_type> && relocate_cannot_throw) {
    const size_type index = lower_bound_index(key);
    if (index >= comp_size_.value || precedes(key, data()[index].key)) {
      return false;
    }

    erase_at(index);
    return true;
  }

  /// @brief Erase the element at @p pos.
  /// @return An iterator to the element that followed it, or `end()`. If the
  ///         element's destructor erases other elements, the iterator is valid
  ///         but may name a later element; @c metl::erase_if handles that.
  /// @pre @p pos is a dereferenceable iterator into this map; anything else
  ///      aborts, at every hardening level.
  /// @note Takes precedence over `erase(key)` for an iterator argument, also when
  ///       the key converts from a pointer, as `bool` does (#313).
  iterator erase(const_iterator pos) noexcept(relocate_cannot_throw) {
    return erase_position(pos.operator->());
  }

  /// @copydoc erase(const_iterator)
  iterator erase(iterator pos) noexcept(relocate_cannot_throw) { return erase_position(pos.operator->()); }

  /// @brief Remove all elements (destroys each; size becomes 0).
  /// @note An element's destructor may erase from this container, but not insert.
  ///       `erase` allows it too, except for an element that is copied when it is
  ///       relocated: see "Constructors and destructors that use the map" above.
  void clear() noexcept {
    // From the back, in place, as fixed_vector::pop_back: the last element never
    // needs relocating, so nothing is moved and nothing here can throw. size()
    // drops before each destructor runs, so a destructor that erases its own
    // element from this container finds it already gone.
    while (comp_size_.value > 0) {
      METL_DETAIL_REMOVES(*this)
      METL_DETAIL_RUNS(code, *this, removed)
      --comp_size_.value;
      data()[comp_size_.value].~value_type();
    }
  }

  /// @brief Swaps contents and comparators with @p other, element by element: the
  ///        elements both hold are exchanged through a temporary, and the longer one's
  ///        remaining elements are moved across. Each keeps its own storage, so an
  ///        iterator keeps its position, and positions past the new size are invalid.
  /// @note If an element's move, or the comparators' swap, throws part-way,
  ///       neither array is sorted any more, so both are cleared before the
  ///       exception propagates.
  void swap(flat_map& other) noexcept(swap_cannot_throw) {
    if (this == &other) {
      return;
    }
#if !METL_NO_EXCEPTIONS
    if constexpr (!swap_cannot_throw) {
      try {
        swap_contents(other);
      } catch (...) {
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
  // Empties the container after a throw broke its order: [0, end) holds the
  // elements, but for slot `dead` when that is below `end`. It is empty before
  // the first destructor runs (detail/destroy_except.hpp).
  void discard(size_type end, size_type dead) noexcept {
    METL_DETAIL_RUNS(code, *this, removed)
    comp_size_.value = 0;
    detail::destroy_except(data(), end, dead);
  }
  void discard() noexcept { discard(comp_size_.value, comp_size_.value); }

  // The body of swap, without its clear-both-on-throw.
  void swap_contents(flat_map& other) noexcept(swap_cannot_throw) {
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_INSERTS(other)
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_RUNS(other_code, other, any)
    using std::swap;
    swap(comp_size_.functor(), other.comp_size_.functor());
    const size_type common =
        (comp_size_.value < other.comp_size_.value) ? comp_size_.value : other.comp_size_.value;
    swap_common_elements(other, common);
    if (comp_size_.value != other.comp_size_.value) {
      flat_map& shorter = (comp_size_.value < other.comp_size_.value) ? *this : other;
      flat_map& longer = (comp_size_.value < other.comp_size_.value) ? other : *this;
      // Counted into `shorter` as each one exists, so a throw leaves each
      // owning exactly the elements it holds for swap's handler to destroy.
      for (size_type i = common; i < longer.comp_size_.value; ++i) {
        ::new (shorter.slot_address(i)) value_type(static_cast<value_type&&>(longer.data()[i]));
        ++shorter.comp_size_.value;
      }
      while (longer.comp_size_.value > common) {
        --longer.comp_size_.value;
        longer.data()[longer.comp_size_.value].~value_type();
      }
    }
  }

  // Exchanges the first `common` elements of the two maps by relocating each
  // pair through a local: a const key cannot be swapped in place. A throw can
  // leave one slot dead in either array; the handler destroys every live
  // element of both and empties them, so swap's own handler finds nothing left.
  void swap_common_elements(flat_map& other, size_type common) noexcept(swap_cannot_throw) {
    if constexpr (swap_cannot_throw) {
      for (size_type i = 0; i < common; ++i) {
        value_type held(static_cast<value_type&&>(data()[i]));
        data()[i].~value_type();
        ::new (slot_address(i)) value_type(static_cast<value_type&&>(other.data()[i]));
        other.data()[i].~value_type();
        ::new (other.slot_address(i)) value_type(static_cast<value_type&&>(held));
      }
    } else {
      // Both maps report themselves empty meanwhile: when a move throws, `held`
      // is destroyed before the handler runs, with a slot still dead.
      const size_type mine = comp_size_.value;
      const size_type theirs = other.comp_size_.value;
      size_type mine_dead = mine;
      size_type theirs_dead = theirs;
      comp_size_.value = 0;
      other.comp_size_.value = 0;
#if !METL_NO_EXCEPTIONS
      try {
#endif
        for (size_type i = 0; i < common; ++i) {
          value_type held(static_cast<value_type&&>(data()[i]));
          data()[i].~value_type();
          mine_dead = i;
          ::new (slot_address(i)) value_type(static_cast<value_type&&>(other.data()[i]));
          mine_dead = mine;
          other.data()[i].~value_type();
          theirs_dead = i;
          ::new (other.slot_address(i)) value_type(static_cast<value_type&&>(held));
          theirs_dead = theirs;
        }
#if !METL_NO_EXCEPTIONS
      } catch (...) {
        discard(mine, mine_dead);
        other.discard(theirs, theirs_dead);
        throw;
      }
#else
      static_cast<void>(mine_dead);
      static_cast<void>(theirs_dead);
#endif
      comp_size_.value = mine;
      other.comp_size_.value = theirs;
    }
  }

  // Copies a sorted, unique map's elements in order. `size()` counts each one
  // as it is built, so a throwing copy leaves the ones before it to the
  // destructor.
  void append_copies_from(const flat_map& other) {
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_READS(seen, other)
    for (const auto& item : other) {
      ::new (slot_address(comp_size_.value)) value_type(item);
      ++comp_size_.value;
      METL_DETAIL_READ(seen, other)
    }
  }

  // Moves the elements of `other` into this empty container, in order.
  void append_sorted_from(flat_map& other) noexcept(std::is_nothrow_move_constructible_v<value_type>) {
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_RUNS(other_code, other, any)
    for (auto& item : other) {
      ::new (slot_address(comp_size_.value)) value_type(static_cast<value_type&&>(item));
      ++comp_size_.value;
    }
  }
  // Empty map built from the source's comparator as the move
  // constructor hands it over: a copy, or a move for a move-only one (#691).
  struct adopt_compare {};
  flat_map(adopt_compare, detail::functor_move_source_t<Compare> comp) noexcept(
      detail::functor_nothrow_move_constructible_v<Compare>)
      : comp_size_(static_cast<detail::functor_move_source_t<Compare>>(comp), size_type{0}) {}

  METL_NODISCARD value_type* data() noexcept { return storage_.data(); }
  METL_NODISCARD const value_type* data() const noexcept { return storage_.data(); }
  // The iterator at an element index, built from the pointer: an index is a
  // size_type, and the iterator's arithmetic takes a difference_type.
  iterator iterator_at(size_type index) noexcept { return iterator(data() + index); }
  const_iterator iterator_at(size_type index) const noexcept { return const_iterator(data() + index); }

  // The raw slot for placement new. A zero-capacity map holds no element, so
  // no slot is ever reached (METL_DETAIL_NO_SLOT_IS_REACHED).
  void* slot_address(size_type index) noexcept {
    if constexpr (Capacity == 0) {
      METL_DETAIL_NO_SLOT_IS_REACHED();
    }
    return storage_.slot(index);
  }

  // Every comparison goes through here: the const overload of the comparator, on
  // const arguments. That is the call compare_cannot_throw asks about; a direct
  // call from a non-const member could pick another overload, one that throws
  // out of a noexcept lookup (#794).
  template <typename A, typename B>
  METL_NODISCARD bool precedes(const A& a, const B& b) const
      noexcept(detail::nothrow_binary_call_v<const Compare, const A&, const B&>) {
    METL_DETAIL_READS(seen, *this)
    const bool result = static_cast<bool>(comp_size_.functor()(a, b));
    METL_DETAIL_READ(seen, *this)
    return result;
  }

  template <typename K>
  size_type lower_bound_index(const K& key) const noexcept(compare_cannot_throw<K>) {
    size_type first = 0;
    size_type count = comp_size_.value;
    while (count > 0) {
      const size_type step = count / 2;
      const size_type index = first + step;
      if (precedes(data()[index].key, key)) {
        first = index + 1;
        count -= step + 1;
      } else {
        count = step;
      }
    }
    return first;
  }

  template <typename K>
  size_type upper_bound_index(const K& key) const noexcept(compare_cannot_throw<K>) {
    size_type first = 0;
    size_type count = comp_size_.value;
    while (count > 0) {
      const size_type step = count / 2;
      const size_type index = first + step;
      if (!precedes(key, data()[index].key)) {
        first = index + 1;
        count -= step + 1;
      } else {
        count = step;
      }
    }
    return first;
  }

  template <typename K>
  size_type upper_bound_index_from(const K& key, size_type lo) const noexcept(compare_cannot_throw<K>) {
    size_type first = lo;
    size_type count = comp_size_.value - lo;
    while (count > 0) {
      const size_type step = count / 2;
      const size_type index = first + step;
      if (!precedes(key, data()[index].key)) {
        first = index + 1;
        count -= step + 1;
      } else {
        count = step;
      }
    }
    return first;
  }

  template <typename K, typename V>
  METL_NODISCARD bool try_insert_at(size_type index, K&& key, V&& value) {
    if (full()) {
      return false;
    }

    // Build the entry before shifting: `value` may refer to a mapped value in
    // this map (`m.try_emplace(k, m.nth(0).value)`), which the shift moves from.
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    const size_type size_before = comp_size_.value;
    value_type entry{std::forward<K>(key), detail::direct_init<T>(std::forward<V>(value))};
    // A constructor that inserted or erased made `index` and the check for room
    // out of date (#839).
    METL_HARDEN(comp_size_.value == size_before);
    insert_shifting(index, static_cast<value_type&&>(entry));
    return true;
  }

  // Inserts `entry` at `index`, shifting [index, size()) right by one. The
  // element has a const key, so it cannot be move-assigned the way
  // std::vector::insert shifts; each one is relocated by construct-then-destroy
  // instead (shift_right_from). A throw part-way leaves the order broken, so --
  // as std::flat_map does -- the container is emptied to restore its invariant
  // before rethrowing, with every live element destroyed exactly once.
  void insert_shifting(size_type index, value_type&& entry) {
    shift_right_from(index);
    // The shift left slot `index` dead and [0, index) and (index, size()]
    // live. If moving the entry in throws, clean up exactly those, as
    // shift_right_from does, rather than leave a dead slot inside size().
#if !METL_NO_EXCEPTIONS
    try {
#endif
      ::new (slot_address(index)) value_type(static_cast<value_type&&>(entry));
#if !METL_NO_EXCEPTIONS
    } catch (...) {
      discard(comp_size_.value + 1, index);
      throw;
    }
#endif
    ++comp_size_.value;
  }

  // Relocates [index, size()) one slot right by construct-then-destroy. A
  // throw while constructing slot `i` leaves [0, i) live, slot i dead and
  // (i, size()] holding relocated elements; the handler destroys exactly those
  // and empties the container. Slot i is skipped: it is already dead, and
  // destroying it again would be a double destroy.
  void shift_right_from(size_type index) {
    size_type i = comp_size_.value;
#if !METL_NO_EXCEPTIONS
    try {
#endif
      for (; i > index; --i) {
        ::new (slot_address(i)) value_type(static_cast<value_type&&>(data()[i - 1]));
        data()[i - 1].~value_type();
      }
#if !METL_NO_EXCEPTIONS
    } catch (...) {
      discard(comp_size_.value + 1, i);
      throw;
    }
#endif
  }

  iterator erase_position(const value_type* pos) noexcept(relocate_cannot_throw) {
    const size_type index = position_index(pos);
    erase_at(index);
    // A destructor run by the erase may have erased more; never past the end.
    return iterator(data() + (index < comp_size_.value ? index : comp_size_.value));
  }

  // The index of a dereferenceable iterator, checked: an iterator from another
  // container, or end(), would make erase_at move and destroy outside the
  // elements. Compared as addresses, as object_pool::index_of does, since
  // comparing unrelated pointers is unspecified.
  size_type position_index(const value_type* pos) const noexcept {
    const std::uintptr_t offset =
        reinterpret_cast<std::uintptr_t>(pos) - reinterpret_cast<std::uintptr_t>(data());
    // One check covers every iterator a program can hold. Ours are whole
    // elements apart, and another container's storage does not overlap ours,
    // so its iterators land outside the range rather than inside it, misaligned.
    METL_HARDEN(offset < comp_size_.value * sizeof(value_type));
    return static_cast<size_type>(offset / sizeof(value_type));
  }

  void erase_at(size_type index) noexcept(relocate_cannot_throw) {
    detail::erase_relocating<value_type>(*this, storage_, comp_size_.value, index);
  }

  // Entries live in one aligned byte buffer reached as a single
  // value_type[Capacity] array object, so data() + i is in-array arithmetic
  // (the reasoning is in detail/array_storage.hpp).
  // array_storage::data() goes through a reinterpret_cast, which is never
  // constant-evaluable, so nothing that reaches it is constexpr. The constructor
  // is, as it never calls data().
  // At Capacity 0 this is an empty type that answers nullptr for every slot.
  // It still takes a byte as a member: `value_type` is nested here, so no base
  // list can name it (#696).
  detail::array_storage<value_type, Capacity> storage_;
  // The comparator shares a member with the size, so an empty one takes no
  // room (detail/ebo_pair.hpp, #318).
  detail::ebo_pair<Compare, size_type> comp_size_;

 public:
  METL_DETAIL_IN_USE_MEMBER
};

/// @brief Swaps the contents of two flat_maps of the same type, capacity and comparator.
/// Declared only when the elements are move constructible and the comparator is
/// swappable, as member swap needs.
/// Otherwise `using std::swap; swap(a, b)` finds std::swap, but only if the
/// container itself can be move constructed and move assigned.
template <typename Key,
          typename T,
          std::size_t N,
          typename Compare,
          std::enable_if_t<std::is_move_constructible_v<T> && std::is_swappable_v<Compare>, int> = 0>
inline void swap(flat_map<Key, T, N, Compare>& a,
                 flat_map<Key, T, N, Compare>& b) noexcept(noexcept(a.swap(b))) {
  a.swap(b);
}

// ---------------------------------------------------------------------------
// Relational operators
//
// Cross-capacity, like fixed_vector's and fixed_string's: two maps that hold the
// same entries compare equal whatever their declared capacities are, since
// capacity is a storage decision and not part of the value.
//
// The comparator type must match, and that restriction is deliberate rather than
// an oversight. Compare determines the ORDER the entries are stored in, so a
// flat_map<K, V, less> and a flat_map<K, V, greater> holding the same entries
// hold them in opposite sequences; a lexicographic comparison of the two would
// report a difference that says something about the comparators rather than
// about the contents.
// ---------------------------------------------------------------------------

/// @brief True when both maps hold the same entries in the same order.
template <typename Key, typename T, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator==(const flat_map<Key, T, N1, Compare>& lhs,
                               const flat_map<Key, T, N2, Compare>& rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (std::size_t i = 0; i < lhs.size(); ++i) {
    const bool same_key = static_cast<bool>(
        METL_DETAIL_COMPARES(lhs, rhs, lhs.begin().operator->()[i].key == rhs.begin().operator->()[i].key));
    if (!same_key) {
      return false;
    }
    const bool same_value = static_cast<bool>(METL_DETAIL_COMPARES(
        lhs, rhs, lhs.begin().operator->()[i].value == rhs.begin().operator->()[i].value));
    if (!same_value) {
      return false;
    }
  }
  return true;
}

/// @brief True when the maps differ in size or in any entry.
template <typename Key, typename T, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator!=(const flat_map<Key, T, N1, Compare>& lhs,
                               const flat_map<Key, T, N2, Compare>& rhs) {
  return !(lhs == rhs);
}

/// @brief Lexicographic order over the entry sequence, key before value.
template <typename Key, typename T, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator<(const flat_map<Key, T, N1, Compare>& lhs,
                              const flat_map<Key, T, N2, Compare>& rhs) {
  const std::size_t common = lhs.size() < rhs.size() ? lhs.size() : rhs.size();
  for (std::size_t i = 0; i < common; ++i) {
    const bool less_key = static_cast<bool>(
        METL_DETAIL_COMPARES(lhs, rhs, lhs.begin().operator->()[i].key < rhs.begin().operator->()[i].key));
    if (less_key) {
      return true;
    }
    const bool greater_key = static_cast<bool>(
        METL_DETAIL_COMPARES(lhs, rhs, rhs.begin().operator->()[i].key < lhs.begin().operator->()[i].key));
    if (greater_key) {
      return false;
    }
    const bool less_value = static_cast<bool>(METL_DETAIL_COMPARES(
        lhs, rhs, lhs.begin().operator->()[i].value < rhs.begin().operator->()[i].value));
    if (less_value) {
      return true;
    }
    const bool greater_value = static_cast<bool>(METL_DETAIL_COMPARES(
        lhs, rhs, rhs.begin().operator->()[i].value < lhs.begin().operator->()[i].value));
    if (greater_value) {
      return false;
    }
  }
  return lhs.size() < rhs.size();
}

/// @brief `rhs < lhs`.
template <typename Key, typename T, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator>(const flat_map<Key, T, N1, Compare>& lhs,
                              const flat_map<Key, T, N2, Compare>& rhs) {
  return rhs < lhs;
}

/// @brief `!(rhs < lhs)`.
template <typename Key, typename T, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator<=(const flat_map<Key, T, N1, Compare>& lhs,
                               const flat_map<Key, T, N2, Compare>& rhs) {
  return !(rhs < lhs);
}

/// @brief `!(lhs < rhs)`.
template <typename Key, typename T, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator>=(const flat_map<Key, T, N1, Compare>& lhs,
                               const flat_map<Key, T, N2, Compare>& rhs) {
  return !(lhs < rhs);
}

/// @brief Erases every element of @p map for which @p pred returns true.
/// @return The number of elements erased.
/// @note `pred` must not modify @p map. An element's destructor may erase other
///       elements: the search then starts again from the front, so `pred` can be
///       asked about an element twice. The result does not count those elements.
template <typename Key, typename T, std::size_t Capacity, typename Compare, typename Pred>
typename flat_map<Key, T, Capacity, Compare>::size_type erase_if(flat_map<Key, T, Capacity, Compare>& map,
                                                                 Pred pred) {
  typename flat_map<Key, T, Capacity, Compare>::size_type erased = 0;
  for (auto it = map.begin(); it != map.end();) {
    if (pred(*it)) {
      const auto size_before = map.size();
      it = map.erase(it);
      ++erased;
      if constexpr (!std::is_trivially_destructible_v<
                        typename flat_map<Key, T, Capacity, Compare>::value_type>) {
        // The destructor erased more: what is left has moved, so `it` may be
        // past an element not asked about yet (#832).
        if (map.size() + 1 < size_before) {
          it = map.begin();
        }
      }
    } else {
      ++it;
    }
  }
  return erased;
}

METL_DETAIL_ABI_END
}  // namespace metl
