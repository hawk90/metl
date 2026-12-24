#pragma once

/// @file
/// @brief Progress guarantees for `metl::flat_set` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `find`, `contains` | wait-free, `floor(log2(Capacity)) + 2` comparisons |
///   | `lower_bound`, `upper_bound` | wait-free, `floor(log2(Capacity)) + 1` comparisons |
///   | `equal_range` | wait-free, `2 * floor(log2(Capacity)) + 2` comparisons |
///   | `try_emplace`, `emplace` | wait-free, bounded by `Capacity + 1` moves |
///   | `erase`, `erase(iterator)` | wait-free, bounded by `Capacity` moves |
///   | `erase_if` | wait-free, bounded by `Capacity` erases, each bounded by `Capacity` moves |
///   | `clear`, iteration, destructor | wait-free, bounded by `size()` |
///   | copy and move (construct and assign) | wait-free, `size()` copies or moves, no comparisons |
///   | `swap` | wait-free, bounded by the larger `size()` |
///
/// Storage is one sorted array, so lookup is a binary search and modification
/// shifts the tail to keep it sorted. Both bounds are compile-time known. The
/// comparison counts are the same as `flat_map`'s; its header explains them.
///
/// Two things this header does not bound, and cannot: `Compare` must itself be
/// bounded -- a comparator that loops on the key makes every operation above
/// inherit that loop -- and so must `Key`'s move, move assignment and destroy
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

/// @brief Fixed-capacity set of unique keys kept sorted in a flat array.
///
/// Stores up to @c Capacity keys in place with NO heap allocation; the capacity is fixed at
/// compile time. Elements are held in ascending order per @c Compare, giving O(log n) lookup
/// via binary search and O(n) insert/erase (shifting). Not thread-safe.
///
/// @par Iterator invalidation
/// The elements are one sorted, contiguous run. Inserting a new key, or erasing
/// one, shifts the elements at and after its position, invalidating iterators,
/// pointers and references to them; those before it stay valid. Lookups
/// invalidate nothing; `clear` invalidates all. (`std::flat_set` invalidates
/// everything on insert and erase; this is the narrower rule the storage
/// gives.)
///
/// @par Constructors and destructors that use the set
/// The rule for every container is in docs/CHOOSING.md, "What an element may do
/// while a container works on it". A constructor of the new element that inserts
/// into or erases from the set aborts at every hardening level (#839).
///
/// `erase`, `erase_if` and `swap` relocate elements, and so does inserting when `Key`
/// cannot be move-assigned: each is moved to its new slot, then the original is destroyed.
/// A `Key` without a move constructor is copied instead, so the original is a complete
/// object, and its destructor runs while the set is half way through. **Such a destructor
/// must not use the set, not even to look**: it can find a destroyed element, and erasing
/// can destroy one twice or stop at METL_HARDEN (#820). A `Key` whose move leaves the
/// source with nothing to do is not affected.
///
/// @par Exceptions
/// If moving an element throws while an insert or `erase` moves elements inside
/// the array, the set is left empty. One exception: with a `Key` that can be
/// move-assigned, an insert whose first such move throws leaves it unchanged.
/// A throw before those moves changes nothing.
///
/// @tparam Key Element/key type used for ordering and lookup.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
/// @tparam Compare Strict-weak-ordering comparator (transparent comparators enable
///         heterogeneous lookup).
///         A `std::less` you specialize for your key must not throw if its `<` is
///         `noexcept`: a lookup would end in `std::terminate` (#834).
template <typename Key, std::size_t Capacity, typename Compare = std::less<Key>>
// The copy and move operations are the gated ones below, which clang-tidy does not
// recognize as such (detail/copy_move_gate.hpp).
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class flat_set : detail::capacity_storage<detail::array_storage<Key, Capacity>,
                                          detail::no_implicit_copy_move<flat_set<Key, Capacity, Compare>>> {
  static_assert(std::is_object_v<Key> && !std::is_array_v<Key>, METL_DETAIL_OBJECT_TYPE_MESSAGE);

 public:
  using key_type = Key;
  using value_type = Key;
  using key_compare = Compare;
  using value_compare = Compare;
  using size_type = std::size_t;
  using difference_type = std::ptrdiff_t;
  using reference = value_type&;
  using const_reference = const value_type&;
  // Elements are read-only, as in std::set: writing one through an iterator
  // would break the sort order, and a later lookup would miss it (#722).
  using const_iterator = detail::contiguous_iterator<const value_type, flat_set>;
  using iterator = const_iterator;

 private:
  // Declared ahead of the noexcept-specifiers that name them: GCC 10 and
  // older do not look ahead in the class there.
  // The lookups call the comparator in both argument orders; they are noexcept
  // exactly when it cannot throw. See detail/nothrow_call.hpp
  // for why std::less is looked through rather than taken at its word.
  template <typename K>
  static constexpr bool compare_cannot_throw =
      detail::nothrow_binary_call_v<const Compare, const K&, const value_type&> &&
      detail::nothrow_binary_call_v<const Compare, const value_type&, const K&>;
  // erase relocates the tail by move construction.
  static constexpr bool relocate_cannot_throw = std::is_nothrow_move_constructible_v<value_type>;
  // swap swaps the elements both hold and relocates the rest.
  static constexpr bool swap_cannot_throw = std::is_nothrow_move_constructible_v<value_type> &&
                                            std::is_nothrow_swappable_v<Key> &&
                                            std::is_nothrow_swappable_v<Compare>;

 public:
  /// @brief Construct an empty set with a default-constructed comparator.
  /// Constant-initialized at namespace scope since C++20 (see
  /// detail/constant_init.hpp); a local one stores nothing to the buffer.
  constexpr flat_set() noexcept(std::is_nothrow_default_constructible_v<Compare>)
      : comp_size_(detail::value_initialized_functor_t{}, size_type{0}) {
    this->zero_storage_for_constant_init();
  }

  /// @brief Construct an empty set using the given comparator.
  explicit flat_set(const Compare& comp) noexcept(std::is_nothrow_copy_constructible_v<Compare>)
      : comp_size_(comp, size_type{0}) {}

  /// @brief Copy-construct, copying every element from @p other.
  // Element-inserting constructors delegate to the empty constructor first.
  // Once it returns the object is fully constructed, so if copying or moving
  // an element throws part-way, the destructor runs and destroys exactly the
  // elements already inserted; nothing leaks.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  flat_set(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_constructible_v<Compare>,
                          const flat_set&,
                          0> other)
      : flat_set(other.comp_size_.functor()) {
    append_copies_from(other);
  }

  /// @brief Move-construct, moving elements out of @p other and leaving it valid but
  ///        unspecified.
  /// @note The comparator is copied, not moved, so @p other keeps a working one and
  ///       stays usable (#691); a move-only comparator is moved. Every pointer into
  ///       @p other is invalidated.
  /// @note If moving an element throws, @p other is emptied before the exception
  ///       propagates: some of its elements are already moved from, and those no
  ///       longer sit where their value belongs.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  flat_set(detail::gated_param<std::is_move_constructible_v<value_type> &&
                                   detail::functor_move_constructible_v<Compare>,
                               flat_set&&,
                               1> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                                  detail::functor_nothrow_move_constructible_v<Compare>)
      : flat_set(adopt_compare{}, detail::functor_move_source(other.comp_size_.functor())) {
    // `other` is already sorted and unique, so its elements are appended in
    // order: no comparison runs, which is what makes the noexcept above true
    // for a comparator that can throw.
    take_elements_from(other);
  }

  /// @brief Destroy all contained elements.
  ~flat_set() { clear(); }

  /// @brief Copy-assign from @p other (self-assignment safe).
  flat_set& operator=(
      detail::gated_param<std::is_copy_constructible_v<value_type> && std::is_copy_assignable_v<Compare>,
                          const flat_set&,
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
  ///       Every pointer into @p other is invalidated. A throwing move
  ///       empties @p other, as in the move constructor.
  flat_set& operator=(detail::gated_param<
                      std::is_move_constructible_v<value_type> && detail::functor_move_assignable_v<Compare>,
                      flat_set&&,
                      3> other) noexcept(std::is_nothrow_move_constructible_v<value_type> &&
                                         detail::functor_nothrow_move_assignable_v<Compare>) {
    if (this == &other) {
      return *this;
    }

    clear();
    comp_size_.functor() = detail::functor_move_assign_source(other.comp_size_.functor());
    take_elements_from(other);
    return *this;
  }

  /// @brief Iterator to the first element (elements are in ascending order).
  METL_NODISCARD iterator begin() noexcept { return iterator(data()); }
  METL_NODISCARD const_iterator begin() const noexcept { return const_iterator(data()); }
  METL_NODISCARD const_iterator cbegin() const noexcept { return const_iterator(data()); }

  /// @brief Iterator one past the last element.
  METL_NODISCARD iterator end() noexcept { return iterator(data() + comp_size_.value); }
  METL_NODISCARD const_iterator end() const noexcept { return const_iterator(data() + comp_size_.value); }
  METL_NODISCARD const_iterator cend() const noexcept { return const_iterator(data() + comp_size_.value); }

  /// @brief True if the set holds no elements.
  METL_NODISCARD bool empty() const noexcept { return comp_size_.value == 0; }
  /// @brief True if the set has reached its fixed capacity.
  METL_NODISCARD bool full() const noexcept { return comp_size_.value == Capacity; }
  /// @brief Current number of elements.
  METL_NODISCARD size_type size() const noexcept { return comp_size_.value; }
  /// @brief Fixed maximum number of elements (the compile-time @c Capacity).
  METL_NODISCARD size_type capacity() const noexcept { return Capacity; }

  /// @brief Copy of the key comparator.
  METL_NODISCARD Compare key_comp() const noexcept(std::is_nothrow_copy_constructible_v<Compare>) {
    return comp_size_.functor();
  }

  /// @brief Copy of the value comparator (same as the key comparator for a set).
  METL_NODISCARD Compare value_comp() const noexcept(std::is_nothrow_copy_constructible_v<Compare>) {
    return comp_size_.functor();
  }

  /// @brief Explicit positional accessor: the element at 0-based @p index in sorted order.
  /// @note The only positional accessor. There is no positional @c operator[] or @c at, so a
  ///       subscript cannot be mistaken for a key lookup.
  /// @pre @p index < size(); a violation asserts.
  METL_NODISCARD const_reference nth(size_type index) const noexcept {
    METL_ASSERT(index < comp_size_.value);
    return data()[index];
  }

  /// @brief Iterator to the first element not less than @p key.
  METL_NODISCARD iterator lower_bound(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    return iterator_at(lower_bound_index(key));
  }

  METL_NODISCARD const_iterator lower_bound(const key_type& key) const
      noexcept(compare_cannot_throw<key_type>) {
    return iterator_at(lower_bound_index(key));
  }

  /// @brief Iterator to the first element greater than @p key.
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

  /// @brief True if the given key is present.
  METL_NODISCARD bool contains(const key_type& key) const noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    return index < comp_size_.value && !precedes(key, data()[index]);
  }

  /// @brief Iterator to the element equal to @p key, or end().
  METL_NODISCARD iterator find(const key_type& key) noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index])) {
      return iterator_at(index);
    }
    return end();
  }

  METL_NODISCARD const_iterator find(const key_type& key) const noexcept(compare_cannot_throw<key_type>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index])) {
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
    return index < comp_size_.value && !precedes(key, data()[index]);
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD iterator find(const K& key) noexcept(compare_cannot_throw<K>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index])) {
      return iterator_at(index);
    }
    return end();
  }

  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !std::is_same_v<std::decay_t<K>, key_type>>>
  METL_NODISCARD const_iterator find(const K& key) const noexcept(compare_cannot_throw<K>) {
    const size_type index = lower_bound_index(key);
    if (index < comp_size_.value && !precedes(key, data()[index])) {
      return iterator_at(index);
    }
    return end();
  }

  /// @brief Erase one element equivalent to @p key, for a key of another type.
  /// @return @c true if an element was erased; @c false if none matched.
  /// @note One element, even when the comparator matches several to @p key, such as
  ///       a prefix. `std` erases all of them and returns how many (#785). To do
  ///       that here: `while (set.erase(key)) {}`, or `metl::erase_if`.
  template <typename K,
            typename = std::enable_if_t<detail::has_is_transparent_v<Compare> &&
                                        !(std::is_same_v<std::decay_t<K>, key_type> ||
                                          std::is_convertible_v<const K&, const_iterator>)>>
  bool erase(const K& key) noexcept(compare_cannot_throw<K> && relocate_cannot_throw) {
    const size_type index = lower_bound_index(key);
    if (index >= comp_size_.value || precedes(key, data()[index])) {
      return false;
    }

    erase_at(index);
    return true;
  }

  /// @brief Insert @p key only if it is absent, without overflowing.
  /// @return @c {iterator to the new element, true}; @c {iterator to the equal element, false}
  ///         if the key is present; @c {end(), false} if the set is full. A present key is
  ///         checked first, so a full set still finds it.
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
      const size_type index = lower_bound_index(key);
      if (index < comp_size_.value && !precedes(key, data()[index])) {
        return {iterator_at(index), false};
      }
      if (!try_insert_at(index, std::forward<K>(key))) {
        return {end(), false};
      }
      return {iterator_at(index), true};
    }
  }

  /// @brief Insert @p key if it is absent.
  /// @return @c {iterator to the new element, true}, or @c {iterator to the equal element,
  ///         false} if the key is present.
  /// @pre A new key fits; a full set aborts, at every hardening level. Use @c try_emplace otherwise.
  template <typename K>
  std::pair<iterator, bool> emplace(K&& key) {
    const std::pair<iterator, bool> result = try_emplace(std::forward<K>(key));
    // Hard guard, never stripped; see the twin on flat_map::emplace.
    METL_HARDEN(result.first != end());
    return result;
  }

  /// @brief Erase the element equal to the given key, if present.
  /// @return @c true if an element was erased; @c false if the key was not found.
  /// @note `std` returns the count, 0 or 1; `bool` says the same. To count over
  ///       several calls, add to an integer: `auto` deduces `bool` here.
  bool erase(const key_type& key) noexcept(compare_cannot_throw<key_type> && relocate_cannot_throw) {
    const size_type index = lower_bound_index(key);
    if (index >= comp_size_.value || precedes(key, data()[index])) {
      return false;
    }

    erase_at(index);
    return true;
  }

  /// @brief Erase the element at @p pos.
  /// @return An iterator to the element that followed it, or `end()`. If the
  ///         element's destructor erases other elements, the iterator is valid
  ///         but may name a later element; @c metl::erase_if handles that.
  /// @pre @p pos is a dereferenceable iterator into this set; anything else
  ///      aborts, at every hardening level.
  /// @note Takes precedence over `erase(key)` for an iterator argument, also when
  ///       the key converts from a pointer, as `bool` does (#313).
  iterator erase(const_iterator pos) noexcept(relocate_cannot_throw) {
    return erase_position(pos.operator->());
  }

  /// @brief Remove all elements (destroys each; size becomes 0).
  /// @note An element's destructor may erase from this container, but not insert.
  ///       `erase` allows it too, except for an element that is copied when it is
  ///       relocated: see "Constructors and destructors that use the set" above.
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
  ///        elements both hold are swapped in place, and the longer one's
  ///        remaining elements are moved across. Each keeps its own storage, so an
  ///        iterator keeps its position, and positions past the new size are invalid.
  /// @note If an element's move or swap, or the comparators' swap, throws part-way,
  ///       neither array is sorted any more, so both are cleared before the
  ///       exception propagates.
  void swap(flat_set& other) noexcept(swap_cannot_throw) {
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
  void swap_contents(flat_set& other) noexcept(swap_cannot_throw) {
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_INSERTS(other)
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_RUNS(other_code, other, any)
    using std::swap;
    swap(comp_size_.functor(), other.comp_size_.functor());
    const size_type common =
        (comp_size_.value < other.comp_size_.value) ? comp_size_.value : other.comp_size_.value;
    for (size_type i = 0; i < common; ++i) {
      swap(data()[i], other.data()[i]);
    }
    if (comp_size_.value != other.comp_size_.value) {
      flat_set& shorter = (comp_size_.value < other.comp_size_.value) ? *this : other;
      flat_set& longer = (comp_size_.value < other.comp_size_.value) ? other : *this;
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

  // Copies a sorted, unique set's elements in order. `size()` counts each one
  // as it is built, so a throwing copy leaves the ones before it to the
  // destructor.
  void append_copies_from(const flat_set& other) {
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_READS(seen, other)
    for (const auto& item : other) {
      ::new (slot_address(comp_size_.value)) value_type(item);
      ++comp_size_.value;
      METL_DETAIL_READ(seen, other)
    }
  }
  // Leaves `other` empty, also when a move throws part-way: the elements
  // already moved from no longer sit where their value belongs (#802).
  void take_elements_from(flat_set& other) noexcept(std::is_nothrow_move_constructible_v<value_type>) {
#if METL_NO_EXCEPTIONS
    append_sorted_from(other);
#else
    if constexpr (std::is_nothrow_move_constructible_v<value_type>) {
      append_sorted_from(other);
    } else {
      try {
        append_sorted_from(other);
      } catch (...) {
        other.discard();
        throw;
      }
    }
#endif
    other.clear();
  }

  // Moves every element of `other` (sorted, unique) onto the end of this empty
  // container, in order.
  void append_sorted_from(flat_set& other) noexcept(std::is_nothrow_move_constructible_v<value_type>) {
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_RUNS(other_code, other, any)
    for (size_type i = 0; i < other.comp_size_.value; ++i) {
      ::new (slot_address(comp_size_.value)) value_type(static_cast<value_type&&>(other.data()[i]));
      ++comp_size_.value;
    }
  }
  // Empty set built from the source's comparator as the move
  // constructor hands it over: a copy, or a move for a move-only one (#691).
  struct adopt_compare {};
  flat_set(adopt_compare, detail::functor_move_source_t<Compare> comp) noexcept(
      detail::functor_nothrow_move_constructible_v<Compare>)
      : comp_size_(static_cast<detail::functor_move_source_t<Compare>>(comp), size_type{0}) {}

  METL_NODISCARD value_type* data() noexcept { return this->storage().data(); }
  METL_NODISCARD const value_type* data() const noexcept { return this->storage().data(); }
  // The iterator at an element index, built from the pointer: an index is a
  // size_type, and the iterator's arithmetic takes a difference_type.
  iterator iterator_at(size_type index) noexcept { return iterator(data() + index); }
  const_iterator iterator_at(size_type index) const noexcept { return const_iterator(data() + index); }

  // The raw slot for placement new. A zero-capacity set holds no element, so
  // no slot is ever reached (METL_DETAIL_NO_SLOT_IS_REACHED).
  void* slot_address(size_type index) noexcept {
    if constexpr (Capacity == 0) {
      METL_DETAIL_NO_SLOT_IS_REACHED();
    }
    return this->storage().slot(index);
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
      if (precedes(data()[index], key)) {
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
      if (!precedes(key, data()[index])) {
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
      if (!precedes(key, data()[index])) {
        first = index + 1;
        count -= step + 1;
      } else {
        count = step;
      }
    }
    return first;
  }

  template <typename K>
  METL_NODISCARD bool try_insert_at(size_type index, K&& key) {
    if (full()) {
      return false;
    }

    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    const size_type size_before = comp_size_.value;
    value_type entry(std::forward<K>(key));
    // As in flat_map: a constructor that inserted or erased made `index` and
    // the check for room out of date (#839).
    METL_HARDEN(comp_size_.value == size_before);
    insert_shifting(index, static_cast<value_type&&>(entry));
    return true;
  }

  // Inserts `entry` at `index`, shifting [index, size()) right by one, the way
  // std::vector::insert does: move-construct the new last slot, then
  // move-ASSIGN the rest backwards. Every slot in [0, size()) stays a live
  // object throughout, so a throwing move cannot leave a destroyed slot inside
  // the range for the destructor to destroy a second time (a
  // construct-then-destroy loop would). A throw part-way
  // would still leave the order broken, so -- as std::flat_map does -- the
  // container is cleared to restore its invariant before rethrowing.
  void insert_shifting(size_type index, value_type&& entry) {
    if constexpr (std::is_move_assignable_v<value_type>) {
      if (index == comp_size_.value) {
        ::new (slot_address(comp_size_.value)) value_type(static_cast<value_type&&>(entry));
        ++comp_size_.value;
        return;
      }
      ::new (slot_address(comp_size_.value))
          value_type(static_cast<value_type&&>(data()[comp_size_.value - 1]));
      ++comp_size_.value;
#if !METL_NO_EXCEPTIONS
      try {
#endif
        for (size_type i = comp_size_.value - 2; i > index; --i) {
          data()[i] = static_cast<value_type&&>(data()[i - 1]);
        }
        data()[index] = static_cast<value_type&&>(entry);
#if !METL_NO_EXCEPTIONS
      } catch (...) {
        discard();
        throw;
      }
#endif
    } else {
      // A non-assignable element can only be relocated by construct+destroy.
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
  }

  // Relocates [index, size()) one slot right by construct-then-destroy, for an
  // element that cannot be move-assigned. A throw while constructing slot `i`
  // leaves [0, i) live, slot i dead and (i, size()] holding relocated elements;
  // the handler destroys exactly those and empties the container. Slot i is
  // skipped: it is already dead, and destroying it again would be a double
  // destroy.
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
    // By value at Capacity 0, where the storage takes no room.
    auto&& storage = this->storage();
    detail::erase_relocating<value_type>(*this, storage, comp_size_.value, index);
  }

  // The entries live in the capacity_storage base: one aligned byte buffer
  // reached as a single value_type[Capacity] array object, so data() + i is
  // in-array arithmetic (the reasoning is in detail/array_storage.hpp), and
  // nothing at all at Capacity 0 (#696). array_storage::data() goes through a
  // reinterpret_cast, which is never constant-evaluable, so nothing that
  // reaches it is constexpr. The constructor is, as it never calls data().
  //
  // The comparator shares a member with the size, so an empty one takes no
  // room (detail/ebo_pair.hpp, #318).
  detail::ebo_pair<Compare, size_type> comp_size_;

 public:
  METL_DETAIL_IN_USE_MEMBER
};

/// @brief Swaps the contents of two flat_sets of the same type, capacity and comparator.
/// Declared only when the elements and the comparator are swappable.
/// Otherwise `using std::swap; swap(a, b)` finds std::swap, but only if the
/// container itself can be move constructed and move assigned.
template <typename Key,
          std::size_t N,
          typename Compare,
          std::enable_if_t<std::is_swappable_v<Key> && std::is_swappable_v<Compare>, int> = 0>
inline void swap(flat_set<Key, N, Compare>& a, flat_set<Key, N, Compare>& b) noexcept(noexcept(a.swap(b))) {
  a.swap(b);
}

// ---------------------------------------------------------------------------
// Relational operators
//
// Cross-capacity, like fixed_vector's and fixed_string's: two sets that hold the
// same entries compare equal whatever their declared capacities are, since
// capacity is a storage decision and not part of the value.
//
// The comparator type must match, as it decides the order the entries are in.
// ---------------------------------------------------------------------------

/// @brief True when both sets hold the same entries in the same order.
template <typename Key, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator==(const flat_set<Key, N1, Compare>& lhs, const flat_set<Key, N2, Compare>& rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (std::size_t i = 0; i < lhs.size(); ++i) {
    const bool same = static_cast<bool>(
        METL_DETAIL_COMPARES(lhs, rhs, lhs.begin().operator->()[i] == rhs.begin().operator->()[i]));
    if (!same) {
      return false;
    }
  }
  return true;
}

/// @brief True when the sets differ in size or in any entry.
template <typename Key, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator!=(const flat_set<Key, N1, Compare>& lhs, const flat_set<Key, N2, Compare>& rhs) {
  return !(lhs == rhs);
}

/// @brief Lexicographic order over the element sequence.
template <typename Key, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator<(const flat_set<Key, N1, Compare>& lhs, const flat_set<Key, N2, Compare>& rhs) {
  const std::size_t common = lhs.size() < rhs.size() ? lhs.size() : rhs.size();
  for (std::size_t i = 0; i < common; ++i) {
    const bool less = static_cast<bool>(
        METL_DETAIL_COMPARES(lhs, rhs, lhs.begin().operator->()[i] < rhs.begin().operator->()[i]));
    if (less) {
      return true;
    }
    const bool greater = static_cast<bool>(
        METL_DETAIL_COMPARES(lhs, rhs, rhs.begin().operator->()[i] < lhs.begin().operator->()[i]));
    if (greater) {
      return false;
    }
  }
  return lhs.size() < rhs.size();
}

/// @brief `rhs < lhs`.
template <typename Key, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator>(const flat_set<Key, N1, Compare>& lhs, const flat_set<Key, N2, Compare>& rhs) {
  return rhs < lhs;
}

/// @brief `!(rhs < lhs)`.
template <typename Key, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator<=(const flat_set<Key, N1, Compare>& lhs, const flat_set<Key, N2, Compare>& rhs) {
  return !(rhs < lhs);
}

/// @brief `!(lhs < rhs)`.
template <typename Key, std::size_t N1, std::size_t N2, typename Compare>
METL_NODISCARD bool operator>=(const flat_set<Key, N1, Compare>& lhs, const flat_set<Key, N2, Compare>& rhs) {
  return !(lhs < rhs);
}

/// @brief Erases every element of @p set for which @p pred returns true.
/// @return The number of elements erased.
/// @note `pred` must not modify @p set. An element's destructor may erase other
///       elements: the search then starts again from the front, so `pred` can be
///       asked about an element twice. The result does not count those elements.
template <typename Key, std::size_t Capacity, typename Compare, typename Pred>
typename flat_set<Key, Capacity, Compare>::size_type erase_if(flat_set<Key, Capacity, Compare>& set,
                                                              Pred pred) {
  typename flat_set<Key, Capacity, Compare>::size_type erased = 0;
  for (auto it = set.begin(); it != set.end();) {
    if (pred(*it)) {
      const auto size_before = set.size();
      it = set.erase(it);
      ++erased;
      if constexpr (!std::is_trivially_destructible_v<
                        typename flat_set<Key, Capacity, Compare>::value_type>) {
        // The destructor erased more: what is left has moved, so `it` may be
        // past an element not asked about yet (#832).
        if (set.size() + 1 < size_before) {
          it = set.begin();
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
