#pragma once

/// @file
/// @brief Progress guarantees for `metl::fixed_string` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `size`, `empty`, `capacity`, indexing, `c_str` | wait-free, bounded |
///   | `append(span)`, `push_back`, comparison, hashing | wait-free, bounded by `Capacity` |
///   | `swap` | wait-free, bounded by `Capacity` |
///   | construct, assign or append from `const char*` | **bounded by the caller's NUL, not `Capacity`** |
///
/// Everything that works on characters already inside the string is bounded by
/// `Capacity`, which is known at compile time.
///
/// The exception is worth stating plainly: taking a `const char*` means finding its
/// length, and the only thing that ends that scan is the caller's NUL terminator.
/// METL cannot bound it -- a longer string costs more even when only `Capacity`
/// characters will be kept, and a buffer with no NUL in it reads past the end. That
/// is a precondition on the caller, not a bound this header provides. When the
/// input length matters, default-construct and `append` / `try_append` a
/// `metl::span<const char>`: that is the one entry point that takes an explicit
/// length (no constructor or `assign` overload does).
///
/// Single-threaded: this type does not synchronise.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/three_way.hpp"
#include "metl/hash.hpp"
#include "metl/span.hpp"

#include <cstddef>
#include <cstring>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

namespace detail {

// Exactly a C text type: a char pointer or a one-dimensional char array.
// Taken by deduction, so a char array binds as an array and keeps its bound
// instead of decaying to a pointer.
template <typename Text>
struct is_c_text
    : std::integral_constant<bool,
                             std::is_same_v<Text, const char*> || std::is_same_v<Text, char*> ||
                                 (std::is_array_v<Text> && std::rank_v<Text> == 1 &&
                                  std::is_same_v<std::remove_cv_t<std::remove_extent_t<Text>>, char>)> {};

}  // namespace detail

/// Null-terminated character string with a compile-time FIXED capacity.
///
/// Stores up to `Capacity` characters (plus a terminating '\0') inline; performs
/// NO heap allocation. Overflowing operations that assert (constructor, assign,
/// append, push_back) abort by default; the bool-returning members (try_assign,
/// try_append, try_push_back) report overflow instead. Not thread-safe.
///
/// @tparam Capacity Maximum number of characters, excluding the terminator.
/// @note Moving is copying: the source keeps its contents. The other
///       fixed-capacity containers leave a moved-from source valid but unspecified.
template <std::size_t Capacity>
class fixed_string {
 public:
  using value_type = char;
  using size_type = std::size_t;
  using difference_type = std::ptrdiff_t;
  using pointer = char*;
  using const_pointer = const char*;
  using reference = char&;
  using const_reference = const char&;
  using iterator = char*;
  using const_iterator = const char*;

  /// Constructs an empty string.
  constexpr fixed_string() noexcept : storage_{}, size_(0) { storage_[0] = '\0'; }

  /// Constructs from a null-terminated C string.
  /// @pre `text` fits in Capacity. On overflow this asserts (the default handler
  /// aborts) rather than silently truncating. Callers needing a recoverable,
  /// non-asserting path should default-construct and call try_assign(), which reports
  /// overflow via its bool result.
  /// `explicit`, so that assert is never hidden in a conversion at a call site.
  /// Compare with `s == "text"`, which reads the literal in place.
  explicit fixed_string(const char* text) : storage_{}, size_(0) {
    const bool assigned = try_assign(text);
    METL_ASSERT(assigned);
    (void)assigned;
  }

  /// A null pointer is not text: `fixed_string<8> s(nullptr);` and `s(0)` would
  /// reach the `const char*` constructor and stop at its null check at run time.
  fixed_string(std::nullptr_t) = delete;

  /// Returns an iterator to the first character.
  METL_NODISCARD constexpr iterator begin() noexcept { return storage_; }
  METL_NODISCARD constexpr const_iterator begin() const noexcept { return storage_; }
  METL_NODISCARD constexpr const_iterator cbegin() const noexcept { return storage_; }

  /// Returns an iterator one past the last character (at the terminator).
  METL_NODISCARD constexpr iterator end() noexcept { return storage_ + size_; }
  METL_NODISCARD constexpr const_iterator end() const noexcept { return storage_ + size_; }
  METL_NODISCARD constexpr const_iterator cend() const noexcept { return storage_ + size_; }

  /// Returns a pointer to the null-terminated character buffer.
  METL_NODISCARD constexpr pointer data() noexcept { return storage_; }
  /// Returns a pointer to the null-terminated character buffer.
  METL_NODISCARD constexpr const_pointer data() const noexcept { return storage_; }
  /// Returns the null-terminated C string.
  METL_NODISCARD constexpr const_pointer c_str() const noexcept { return storage_; }

  /// Returns true if the string has zero length.
  METL_NODISCARD constexpr bool empty() const noexcept { return size_ == 0; }
  /// Returns true if the string has reached its fixed capacity.
  METL_NODISCARD constexpr bool full() const noexcept { return size_ == Capacity; }
  /// Returns the number of characters (excluding the terminator).
  METL_NODISCARD constexpr size_type size() const noexcept { return size_; }
  /// Returns the number of characters (excluding the terminator).
  METL_NODISCARD constexpr size_type length() const noexcept { return size_; }
  /// Returns the fixed capacity (`Capacity`), excluding the terminator.
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }
  /// Returns the fixed capacity (`Capacity`); always equal to capacity().
  METL_NODISCARD constexpr size_type max_size() const noexcept { return Capacity; }

  /// Accesses the character at `index`.
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD reference operator[](size_type index) noexcept {
    METL_ASSERT(index < size_);
    return storage_[index];
  }

  /// Accesses the character at `index`.
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD const_reference operator[](size_type index) const noexcept {
    METL_ASSERT(index < size_);
    return storage_[index];
  }

  /// Returns a reference to the first character.
  /// @pre String is non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference front() noexcept {
    METL_ASSERT(size_ > 0);
    return storage_[0];
  }

  /// Returns a reference to the first character.
  /// @pre String is non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference front() const noexcept {
    METL_ASSERT(size_ > 0);
    return storage_[0];
  }

  /// Returns a reference to the last character.
  /// @pre String is non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference back() noexcept {
    METL_ASSERT(size_ > 0);
    return storage_[size_ - 1];
  }

  /// Returns a reference to the last character.
  /// @pre String is non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference back() const noexcept {
    METL_ASSERT(size_ > 0);
    return storage_[size_ - 1];
  }

  /// Clears the string to zero length.
  void clear() noexcept {
    size_ = 0;
    storage_[0] = '\0';
  }

  /// Swaps contents with `other`: the characters up to the longer one's
  /// terminator, and the sizes. Pointers and iterators keep their position.
  void swap(fixed_string& other) noexcept {
    const size_type through = size_ < other.size_ ? other.size_ : size_;
    for (size_type i = 0; i <= through; ++i) {
      const char ch = storage_[i];
      storage_[i] = other.storage_[i];
      other.storage_[i] = ch;
    }
    const size_type size = size_;
    size_ = other.size_;
    other.size_ = size;
  }

  /// Appends `ch` if there is room.
  /// @return true on success; false if the string is full (no assert).
  METL_NODISCARD bool try_push_back(char ch) noexcept {
    if (full()) {
      return false;
    }

    storage_[size_] = ch;
    ++size_;
    storage_[size_] = '\0';
    return true;
  }

  /// Appends `ch`.
  /// @pre String is not full; overflow asserts and aborts. Use try_push_back for
  /// a non-asserting path.
  void push_back(char ch) noexcept {
    const bool appended = try_push_back(ch);
    METL_ASSERT(appended);
    (void)appended;
  }

  /// Removes the last character.
  /// @pre String is non-empty; asserts and aborts otherwise.
  void pop_back() noexcept {
    const bool removed = try_remove_last();
    METL_ASSERT(removed);
    (void)removed;
  }

  /// Replaces the contents with the null-terminated string `text`.
  /// @return true on success; false if `text` does not fit (contents unchanged).
  /// @pre `text != nullptr`.
  METL_NODISCARD bool try_assign(const char* text) noexcept {
    METL_HARDEN(text != nullptr);

    const size_type input_size = string_length(text);
    if (input_size > Capacity) {
      return false;
    }

    copy_in(0, text, input_size);

    size_ = input_size;
    storage_[size_] = '\0';
    return true;
  }

  /// Replaces the contents with the null-terminated string `text`.
  /// @pre `text != nullptr` and `text` fits; overflow asserts and aborts. Use
  /// try_assign for a non-asserting path.
  void assign(const char* text) noexcept {
    const bool assigned = try_assign(text);
    METL_ASSERT(assigned);
    (void)assigned;
  }

  /// Appends the null-terminated string `text`.
  /// @return true on success; false if it does not fit (contents unchanged).
  /// @pre `text != nullptr`.
  METL_NODISCARD bool try_append(const char* text) noexcept {
    METL_HARDEN(text != nullptr);

    const size_type input_size = string_length(text);
    if (!can_append(input_size)) {
      return false;
    }

    copy_in(size_, text, input_size);

    size_ += input_size;
    storage_[size_] = '\0';
    return true;
  }

  /// Appends the characters viewed by `text`, which may view this string's own
  /// bytes, its terminator included.
  /// @return true on success; false if they do not fit (contents unchanged).
  METL_NODISCARD bool try_append(span<const char> text) noexcept {
    if (!can_append(text.size())) {
      return false;
    }

    copy_in(size_, text.data(), text.size());

    size_ += text.size();
    storage_[size_] = '\0';
    return true;
  }

  /// Appends the null-terminated string `text`.
  /// @pre `text != nullptr` and `text` fits; overflow asserts and aborts. Use
  /// try_append for a non-asserting path.
  void append(const char* text) noexcept {
    const bool appended = try_append(text);
    METL_ASSERT(appended);
    (void)appended;
  }

  /// Appends the characters viewed by `text`.
  /// @pre The characters fit; overflow asserts and aborts. Use try_append for a
  /// non-asserting path.
  void append(span<const char> text) noexcept {
    const bool appended = try_append(text);
    METL_ASSERT(appended);
    (void)appended;
  }

  /// Returns a span viewing the current characters (excluding the terminator).
  METL_NODISCARD span<char> as_span() noexcept { return span<char>(storage_, size_); }
  /// Returns a read-only span viewing the current characters.
  METL_NODISCARD span<const char> as_span() const noexcept { return span<const char>(storage_, size_); }

  /// Returns true if both strings have equal length and characters.
  friend bool operator==(const fixed_string& lhs, const fixed_string& rhs) noexcept {
    if (lhs.size_ != rhs.size_) {
      return false;
    }

    for (size_type i = 0; i < lhs.size_; ++i) {
      if (lhs.storage_[i] != rhs.storage_[i]) {
        return false;
      }
    }

    return true;
  }

  /// Returns true if the strings differ in length or any character.
  friend bool operator!=(const fixed_string& lhs, const fixed_string& rhs) noexcept { return !(lhs == rhs); }

  /// @name Comparison with C text
  /// Compares in place. A `const char*` or `char*` is read up to its
  /// terminator. A `char[N]` or `const char[N]`, string literals included, is
  /// read up to its first NUL and never past N, as `fnv1a_hash` reads it, so
  /// a lookup with an unterminated array key hashes and compares the same
  /// characters. Without these overloads a literal converted through the
  /// constructor, which asserts when the literal is longer than Capacity:
  /// `s == "too long"` aborted instead of returning false.
  /// @pre A pointer `text` is not null and is NUL-terminated.
  /// @{
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator==(const fixed_string& lhs, const Text& text) noexcept {
    return lhs.compare_text(text) == 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator==(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) == 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator!=(const fixed_string& lhs, const Text& text) noexcept {
    return lhs.compare_text(text) != 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator!=(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) != 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator<(const fixed_string& lhs, const Text& text) noexcept {
    return lhs.compare_text(text) < 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator<(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) > 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator>(const fixed_string& lhs, const Text& text) noexcept {
    return lhs.compare_text(text) > 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator>(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) < 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator<=(const fixed_string& lhs, const Text& text) noexcept {
    return lhs.compare_text(text) <= 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator<=(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) >= 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator>=(const fixed_string& lhs, const Text& text) noexcept {
    return lhs.compare_text(text) >= 0;
  }
  template <typename Text, typename = std::enable_if_t<detail::is_c_text<Text>::value>>
  friend bool operator>=(const Text& text, const fixed_string& rhs) noexcept {
    return rhs.compare_text(text) <= 0;
  }
  /// @}

 private:
  // Removes the last character if there is one; false if the string is empty.
  METL_NODISCARD bool try_remove_last() noexcept {
    if (empty()) {
      return false;
    }
    --size_;
    storage_[size_] = '\0';
    return true;
  }

  template <typename Text>
  int compare_text(const Text& text) const noexcept {
    if constexpr (std::is_array_v<Text>) {
      return compare_c(text, std::extent_v<Text>);
    } else {
      return compare_c(text, static_cast<size_type>(-1));
    }
  }

  // <0, 0 or >0 as *this orders before, equal to or after `text`, comparing as
  // unsigned char like the fixed_string operators. Reads `text` up to its
  // terminator and never at or past `bound`.
  int compare_c(const char* text, size_type bound) const noexcept {
    METL_HARDEN(text != nullptr);
    for (size_type i = 0; i < size_; ++i) {
      if (i == bound || text[i] == '\0') {
        return 1;  // text is a proper prefix of *this
      }
      const auto mine = static_cast<unsigned char>(storage_[i]);
      const auto theirs = static_cast<unsigned char>(text[i]);
      if (mine != theirs) {
        return mine < theirs ? -1 : 1;
      }
    }
    return (size_ == bound || text[size_] == '\0') ? 0 : -1;  // else *this is a proper prefix of text
  }

  static size_type string_length(const char* text) noexcept {
    size_type length = 0;
    while (text[length] != '\0') {
      ++length;
    }
    return length;
  }

  METL_NODISCARD constexpr bool can_append(size_type count) const noexcept {
    return count <= (Capacity - size_);
  }

  // Copies `count` characters to `storage_[offset]`. Every caller has already
  // checked `offset + count <= Capacity`. `source` may be this string's own
  // bytes on either side of `offset`, terminator included, so the copy must
  // handle overlap both ways; an empty span's null `data()` must not reach
  // memmove. Written through a pointer rather than
  // `storage_[offset + i]`: GCC 15+ (-Waggressive-loop-optimizations) analyses
  // the refused path of a literal longer than Capacity, where that check has
  // already returned, and reports the subscript there as undefined behaviour.
  void copy_in(size_type offset, const char* source, size_type count) noexcept {
    char* destination = storage_ + offset;
    if (count != 0) {
      std::memmove(destination, source, count);
    }
  }

  char storage_[Capacity + 1];
  size_type size_;
};

/// Swaps the contents of two strings of the same capacity.
template <std::size_t Capacity>
inline void swap(fixed_string<Capacity>& a, fixed_string<Capacity>& b) noexcept {
  a.swap(b);
}

/// Returns true if both strings have equal length and characters.
///
/// Cross-capacity overload: compares by byte content, NOT by capacity, so a
/// `fixed_string<N1>` and a `fixed_string<M>` holding the same characters
/// compare equal. (The same-capacity case is served by the in-class friend
/// operator, which is a better match and wins overload resolution.)
template <std::size_t N1, std::size_t N2>
inline bool operator==(const fixed_string<N1>& lhs, const fixed_string<N2>& rhs) noexcept {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (std::size_t i = 0; i < lhs.size(); ++i) {
    if (lhs[i] != rhs[i]) {
      return false;
    }
  }
  return true;
}

/// Returns true if the strings differ in length or any character.
template <std::size_t N1, std::size_t N2>
inline bool operator!=(const fixed_string<N1>& lhs, const fixed_string<N2>& rhs) noexcept {
  return !(lhs == rhs);
}

#if METL_DETAIL_HAS_THREE_WAY
// clang-format off
/// Three-way comparison by byte content (C++20), with the same unsigned-char
/// order as operator<.
template <std::size_t N1, std::size_t N2>
constexpr std::strong_ordering operator<=>(const fixed_string<N1>& lhs, const fixed_string<N2>& rhs) noexcept {
  const std::size_t n = (lhs.size() < rhs.size()) ? lhs.size() : rhs.size();
  for (std::size_t i = 0; i < n; ++i) {
    const auto l = static_cast<unsigned char>(lhs[i]);
    const auto r = static_cast<unsigned char>(rhs[i]);
    if (l != r) {
      return l <=> r;
    }
  }
  return lhs.size() <=> rhs.size();
}
// clang-format on
#endif

/// Lexicographically compares two strings by byte content (not capacity).
template <std::size_t N1, std::size_t N2>
inline bool operator<(const fixed_string<N1>& lhs, const fixed_string<N2>& rhs) noexcept {
  const std::size_t n = (lhs.size() < rhs.size()) ? lhs.size() : rhs.size();
  // Compare as unsigned char, as std::char_traits<char>::compare does: a plain
  // `char` is signed on most targets, which sorted "\xff" before "a".
  for (std::size_t i = 0; i < n; ++i) {
    const auto l = static_cast<unsigned char>(lhs[i]);
    const auto r = static_cast<unsigned char>(rhs[i]);
    if (l != r) {
      return l < r;
    }
  }
  return lhs.size() < rhs.size();
}

/// Lexicographically compares two strings by byte content (not capacity).
template <std::size_t N1, std::size_t N2>
inline bool operator>(const fixed_string<N1>& lhs, const fixed_string<N2>& rhs) noexcept {
  return rhs < lhs;
}

/// Lexicographically compares two strings by byte content (not capacity).
template <std::size_t N1, std::size_t N2>
inline bool operator<=(const fixed_string<N1>& lhs, const fixed_string<N2>& rhs) noexcept {
  return !(rhs < lhs);
}

/// Lexicographically compares two strings by byte content (not capacity).
template <std::size_t N1, std::size_t N2>
inline bool operator>=(const fixed_string<N1>& lhs, const fixed_string<N2>& rhs) noexcept {
  return !(lhs < rhs);
}

METL_DETAIL_ABI_END
}  // namespace metl

namespace std {

/// @brief std::hash specialization hashing the string's byte content
/// (length-aware) via metl::fnv1a, so equal-content strings hash equally
/// regardless of capacity and fixed_string works as a hash/flat-map key.
template <std::size_t Capacity>
struct hash<::metl::fixed_string<Capacity>> {
  size_t operator()(const ::metl::fixed_string<Capacity>& s) const noexcept {
    return ::metl::fnv1a(reinterpret_cast<const unsigned char*>(s.data()), s.size());
  }
};

}  // namespace std
