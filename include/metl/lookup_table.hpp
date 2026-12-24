#pragma once

/// @file
/// @brief Progress guarantees for `metl::lookup_table` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `find_value`, `contains`, `value_or` | wait-free, bounded by `Size` comparisons |
///   | `nth`, `size` | wait-free, bounded |
///
/// The table is a flat array scanned linearly, so a lookup costs at most `Size`
/// comparisons -- a template parameter, fixed when the table is declared. The type
/// is `constexpr` throughout, so a lookup on a compile-time key usually costs
/// nothing at run time at all.
///
/// `Size` is small by construction; if it is not, a `metl::flat_map` searches the
/// same data in `floor(log2(Size)) + 2` comparisons instead.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/array_or_empty.hpp"

#include <array>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// A single key/value pair stored in a lookup_table.
// Padded for an over-aligned Value (C4324 on MSVC, #784).
METL_DETAIL_PADDING_OK_BEGIN
template <typename Key, typename Value>
struct lookup_entry {
  Key key;
  Value value;
};
METL_DETAIL_PADDING_OK_END

/// Immutable key/value lookup table with a compile-time FIXED size.
///
/// Holds exactly `Size` entries in inline storage (a std::array, or nothing at all
/// when `Size` is 0); performs NO
/// heap allocation. Lookups are a linear scan, so it is intended for small,
/// often constexpr, tables. Entries are fixed at construction. Not thread-safe
/// for concurrent mutation, but const lookups are safe to share.
///
/// Keys are not checked for duplicates: `nth` reaches every entry, and a lookup
/// finds the first one with the key.
///
/// @tparam Key Key type (compared with operator==).
/// @tparam Value Mapped value type.
/// @tparam Size Number of entries (fixed at compile time).
/// @note `noexcept` on the constructor, `find_value`, `contains` and `value_or` is
///       conditional on `Key`/`Value` copies and `Key`'s `operator==` not
///       throwing, so a throwing type propagates its exception instead of
///       terminating.
template <typename Key, typename Value, std::size_t Size>
class lookup_table {
  static_assert(std::is_object_v<Key> && !std::is_array_v<Key>, METL_DETAIL_OBJECT_TYPE_MESSAGE);
  static_assert(std::is_object_v<Value> && !std::is_array_v<Value>, METL_DETAIL_OBJECT_TYPE_MESSAGE);

 public:
  using key_type = Key;
  using mapped_type = Value;
  using value_type = lookup_entry<Key, Value>;
  using size_type = std::size_t;

 private:
  static constexpr bool nothrow_compare = noexcept(std::declval<const Key&>() == std::declval<const Key&>());
  static constexpr bool nothrow_copy_entries = std::is_nothrow_copy_constructible_v<value_type>;
  static constexpr bool nothrow_copy_value = std::is_nothrow_copy_constructible_v<Value>;

 public:
  /// Constructs a table with value-initialized entries. They are entries like
  /// any other, so unless `Size` is 0, `contains(Key{})` is true.
  constexpr lookup_table() noexcept(std::is_nothrow_default_constructible_v<value_type>) : entries_{} {}

  /// Constructs a table from an array of `Size` entries.
  constexpr lookup_table(const std::array<value_type, Size>& entries) noexcept(nothrow_copy_entries)
      : entries_(entries) {}

  /// Returns the fixed number of entries (`Size`).
  METL_NODISCARD constexpr size_type size() const noexcept { return Size; }
  /// Returns true if the table has no entries.
  METL_NODISCARD constexpr bool empty() const noexcept { return Size == 0; }

  /// The entry at 0-based `index`, in the order the table was built.
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD constexpr const value_type& nth(size_type index) const noexcept {
    METL_ASSERT(index < Size);
    if constexpr (Size > 0) {
      return entries_[index];
    } else {
      // An empty table has no entry to name; the assert above has already
      // failed at every hardening level but NONE, where this is undefined
      // behaviour, as `std::array<T, 0>::operator[]` is.
      METL_UNREACHABLE();
    }
  }

  /// Returns true if any entry has a key equal to `key`.
  METL_NODISCARD constexpr bool contains(const key_type& key) const noexcept(nothrow_compare) {
    return find_value(key) != nullptr;
  }

  /// Finds the value mapped to `key` via a linear scan.
  /// @return Pointer to the mapped value, or nullptr if `key` is not present.
  /// @note Named as on `flat_map` and `static_unordered_map`, where `find`
  ///       returns an iterator. The table has no iterators, so it has no `find`.
  METL_NODISCARD constexpr const mapped_type* find_value(const key_type& key) const
      noexcept(nothrow_compare) {
    if constexpr (Size > 0) {
      for (size_type i = 0; i < Size; ++i) {
        if (entries_[i].key == key) {
          return detail::addressof(entries_[i].value);
        }
      }
    }
    (void)key;
    return nullptr;
  }

  /// Returns the value mapped to `key`, or `fallback` if `key` is not present.
  METL_NODISCARD constexpr mapped_type value_or(const key_type& key, mapped_type fallback) const
      noexcept(nothrow_compare && nothrow_copy_value && std::is_nothrow_move_constructible_v<Value>) {
    const mapped_type* value = find_value(key);
    return value != nullptr ? *value : fallback;
  }

 private:
  // A zero-length table is an empty type, not std::array<T, 0>, which libc++
  // makes as big as one element (#696).
  detail::array_or_empty_t<value_type, Size> entries_;
};

/// Creates a lookup_table from an array of entries, deducing its template args.
template <typename Key, typename Value, std::size_t Size>
METL_NODISCARD constexpr lookup_table<Key, Value, Size>
make_lookup_table(const std::array<lookup_entry<Key, Value>, Size>& entries) noexcept(
    std::is_nothrow_copy_constructible_v<lookup_entry<Key, Value>>) {
  return lookup_table<Key, Value, Size>(entries);
}

METL_DETAIL_ABI_END
}  // namespace metl
