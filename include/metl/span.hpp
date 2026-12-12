#pragma once

/// @file
/// @brief Progress guarantees for `metl::span` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | every operation in this header | wait-free, bounded |
///
/// A span is a pointer and a length. Constructing, subspanning, indexing, and
/// iterating touch only those two values -- no element is copied, nothing is
/// searched, and nothing is owned. `first`, `last`, and `subspan` return a new span
/// rather than moving data.

#include "metl/compiler.hpp"
#include "metl/config.hpp"

#include <array>
#include <cstddef>
#include <iterator>
#include <type_traits>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// Sentinel extent value denoting a span whose length is known only at runtime.
inline constexpr std::size_t dynamic_extent = static_cast<std::size_t>(-1);

template <typename T, std::size_t Extent = dynamic_extent>
class span;

namespace detail {

template <typename T>
struct is_span_helper : std::false_type {};

template <typename T, std::size_t N>
struct is_span_helper<span<T, N>> : std::true_type {};

template <typename T>
struct remove_cvref {
  using type = std::remove_cv_t<std::remove_reference_t<T>>;
};

template <typename T>
using remove_cvref_t = typename remove_cvref<T>::type;

// Detect data() and size() member functions on container-like types.
template <typename C, typename = void>
struct has_data_size : std::false_type {};

template <typename C>
struct has_data_size<C,
                     std::enable_if_t<!std::is_array_v<typename remove_cvref<C>::type> &&
                                          !is_span_helper<typename remove_cvref<C>::type>::value,
                                      decltype(static_cast<void>(std::declval<C&>().data()),
                                               static_cast<void>(std::declval<C&>().size()))>>
    : std::true_type {};

// The size of `C` when its type fixes it: N for a std::array<T, N>, as std::span
// gives only std::array a static extent; dynamic_extent for any other container,
// whose size() is checked at run time.
template <typename C>
struct static_extent_of_impl : std::integral_constant<std::size_t, dynamic_extent> {};

template <typename T, std::size_t N>
struct static_extent_of_impl<std::array<T, N>> : std::integral_constant<std::size_t, N> {};

template <typename C>
struct static_extent_of : static_extent_of_impl<remove_cvref_t<C>> {};

// A container of static size N may view as span<T, Extent> only if the sizes
// can agree; a container of run-time size always may (checked at run time).
template <std::size_t Extent, typename C>
inline constexpr bool extent_compatible_v =
    Extent == dynamic_extent || static_extent_of<C>::value == dynamic_extent ||
    static_extent_of<C>::value == Extent;

// Implicit, as std::span's, when nothing can mismatch at run time: a dynamic
// span, or a source whose static size is the span's extent.
template <std::size_t Extent, std::size_t SourceExtent>
inline constexpr bool implicit_extent_v = Extent == dynamic_extent || SourceExtent == Extent;

template <typename T, typename U>
struct is_qualification_convertible : std::integral_constant<bool, std::is_convertible_v<U (*)[], T (*)[]>> {
};

// The end of an iterator-pair range: a pointer to `T` or to a less qualified
// `T`, never a derived class.
template <typename T, typename Last>
inline constexpr bool span_last_v =
    std::is_pointer_v<Last> && is_qualification_convertible<T, std::remove_pointer_t<Last>>::value;

// Storage helper: stores only data when extent is fixed; data + size otherwise.
template <typename T, std::size_t Extent>
struct span_storage {
  T* data;
  static constexpr std::size_t size = Extent;

  constexpr span_storage() noexcept : data(nullptr) {}
  constexpr span_storage(T* ptr, std::size_t /*count*/) noexcept : data(ptr) {}
};

template <typename T>
struct span_storage<T, dynamic_extent> {
  T* data;
  std::size_t size;

  constexpr span_storage() noexcept : data(nullptr), size(0) {}
  constexpr span_storage(T* ptr, std::size_t count) noexcept : data(ptr), size(count) {}
};

}  // namespace detail

/// Non-owning view over a contiguous sequence of `T`, like std::span (C++17).
///
/// Stores only a pointer (and, for dynamic extent, a length); owns NO storage
/// and performs NO allocation. The viewed range must outlive the span. Element
/// access asserts (aborts) on out-of-range indices rather than throwing.
///
/// @tparam T Element type (may be const-qualified for a read-only view).
/// @tparam Extent Fixed length, or dynamic_extent for a runtime length.
template <typename T, std::size_t Extent>
class span {
  static_assert(std::is_object_v<T>,
                "span requires an object element type: not a reference, function or void");

 public:
  using element_type = T;
  using value_type = std::remove_cv_t<T>;
  using size_type = std::size_t;
  using difference_type = std::ptrdiff_t;
  using pointer = T*;
  using const_pointer = const T*;
  using reference = T&;
  using const_reference = const T&;
  using iterator = pointer;
  using const_iterator = const_pointer;
  using reverse_iterator = std::reverse_iterator<iterator>;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;

  static constexpr size_type extent = Extent;

  /// Constructs an empty span. Enabled only when Extent == 0 or dynamic_extent.
  template <std::size_t E = Extent, typename = std::enable_if_t<E == 0 || E == dynamic_extent>>
  constexpr span() noexcept : storage_(nullptr, 0) {}

  /// Constructs a span over `count` elements starting at `ptr`.
  /// @pre For a fixed extent, `count == Extent`; asserts otherwise.
  /// @note Explicit for a fixed extent, as std::span's `explicit(extent !=
  ///       dynamic_extent)`: the count is only checked at run time, so the
  ///       conversion is spelled out. C++17 has no `explicit(bool)`, so each
  ///       constructor that std makes conditionally explicit is a pair here.
  template <std::size_t E = Extent, std::enable_if_t<E == dynamic_extent, int> = 0>
  constexpr span(pointer ptr, size_type count) noexcept : storage_(ptr, count) {}

  template <std::size_t E = Extent, std::enable_if_t<E != dynamic_extent, int> = 0>
  constexpr explicit span(pointer ptr, size_type count) noexcept : storage_(ptr, count) {
    METL_HARDEN(count == Extent);
  }

  /// A pointer to another element type, such as a derived class, is refused,
  /// as by std::span: the span would step by `sizeof(T)` through elements of
  /// another size. Only a qualification conversion (`int*` to `const int*`)
  /// is accepted, as for the array, container and span constructors.
  template <typename U,
            std::enable_if_t<!detail::is_qualification_convertible<T, U>::value &&
                                 std::is_convertible_v<U*, pointer>,
                             int> = 0>
  span(U* ptr, size_type count) = delete;

  /// Constructs a span over the range [first, last).
  /// @pre `last >= first`, and for a fixed extent the length equals Extent.
  /// @note `last` is a pointer to `T` or to a less qualified `T`, as
  ///       std::span's iterator-pair form accepts: `span<const int>(p, p + 3)`
  ///       with an `int* p`. A template on `Last`, so that `span(ptr, 0)` picks
  ///       the count constructor: a literal 0 is a null pointer constant and
  ///       would be ambiguous between the two. Explicit for a fixed extent, as
  ///       the count form.
  template <typename Last,
            std::size_t E = Extent,
            std::enable_if_t<detail::span_last_v<T, Last> && E == dynamic_extent, int> = 0>
  constexpr span(pointer first, Last last) noexcept : storage_(first, static_cast<size_type>(last - first)) {
    METL_HARDEN(last >= first);
  }

  template <typename Last,
            std::size_t E = Extent,
            std::enable_if_t<detail::span_last_v<T, Last> && E != dynamic_extent, int> = 0>
  constexpr explicit span(pointer first, Last last) noexcept
      : storage_(first, static_cast<size_type>(last - first)) {
    METL_HARDEN(last >= first);
    METL_HARDEN(static_cast<size_type>(last - first) == Extent);
  }

  /// As for the count form: a `first` of another element type is refused.
  template <typename U,
            typename Last,
            std::enable_if_t<!detail::is_qualification_convertible<T, U>::value &&
                                 std::is_convertible_v<U*, pointer> && std::is_pointer_v<Last>,
                             int> = 0>
  span(U* first, Last last) = delete;

  /// Constructs a span viewing all `N` elements of a C array.
  /// METL_LIFETIME_BOUND: the span refers into `array`; the array must outlive
  /// the span. clang flags obvious dangling (e.g. binding to a temporary array).
  template <std::size_t N, typename = std::enable_if_t<Extent == dynamic_extent || Extent == N>>
  constexpr span(element_type (&array METL_LIFETIME_BOUND)[N]) noexcept : storage_(array, N) {}

  /// Constructs a span viewing a container that exposes compatible data()/size().
  /// @pre For a fixed extent, `container.size() == Extent`; asserts otherwise.
  ///      A std::array is checked at compile time instead: a mismatch does
  ///      not compile.
  /// @note Implicit for a dynamic extent or a matching std::array, as std::span;
  ///       explicit otherwise, since only a run-time check can catch a mismatch.
  // Container constructor: enabled for types exposing data()/size() with compatible element type.
  template <
      typename C,
      std::enable_if_t<detail::has_data_size<C&>::value && !std::is_same_v<detail::remove_cvref_t<C>, span> &&
                           detail::is_qualification_convertible<
                               T,
                               std::remove_pointer_t<decltype(std::declval<C&>().data())>>::value &&
                           detail::extent_compatible_v<Extent, C> &&
                           detail::implicit_extent_v<Extent, detail::static_extent_of<C>::value>,
                       int> = 0>
  // METL_LIFETIME_BOUND: the span views `container`'s storage; the container
  // must outlive the span. clang flags obvious dangling (e.g. a span bound to a
  // temporary container).
  constexpr span(C& container METL_LIFETIME_BOUND) noexcept(noexcept(std::declval<C&>().data()) &&
                                                            noexcept(std::declval<C&>().size()))
      : storage_(container.data(), container.size()) {}

  template <
      typename C,
      std::enable_if_t<detail::has_data_size<C&>::value && !std::is_same_v<detail::remove_cvref_t<C>, span> &&
                           detail::is_qualification_convertible<
                               T,
                               std::remove_pointer_t<decltype(std::declval<C&>().data())>>::value &&
                           detail::extent_compatible_v<Extent, C> &&
                           !detail::implicit_extent_v<Extent, detail::static_extent_of<C>::value>,
                       int> = 0>
  constexpr explicit span(C& container METL_LIFETIME_BOUND) noexcept(noexcept(std::declval<C&>().data()) &&
                                                                     noexcept(std::declval<C&>().size()))
      : storage_(container.data(), container.size()) {
    METL_HARDEN(container.size() == Extent);
  }

  /// Constructs a span of const elements viewing an rvalue container, as
  /// std::span does: `f(std::vector<int>{1, 2})` for a `span<const int>`
  /// parameter. The container must outlive the span, which a temporary does
  /// for the call it is an argument of (#316).
  /// @note Implicit or explicit, and checked, as the lvalue form above.
  template <
      typename C,
      typename E = T,
      std::enable_if_t<std::is_const_v<E> && !std::is_lvalue_reference_v<C> &&
                           detail::has_data_size<const C&>::value &&
                           !std::is_same_v<detail::remove_cvref_t<C>, span> &&
                           detail::is_qualification_convertible<
                               T,
                               std::remove_pointer_t<decltype(std::declval<const C&>().data())>>::value &&
                           detail::extent_compatible_v<Extent, C> &&
                           detail::implicit_extent_v<Extent, detail::static_extent_of<C>::value>,
                       int> = 0>
  // Implicit, as the lvalue constructor above and std::span's; read through a
  // const reference, never moved from, so it is not forwarded.
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,cppcoreguidelines-missing-std-forward)
  constexpr span(C&& container METL_LIFETIME_BOUND) noexcept(noexcept(std::declval<const C&>().data()) &&
                                                             noexcept(std::declval<const C&>().size()))
      : storage_(static_cast<const C&>(container).data(), static_cast<const C&>(container).size()) {}

  template <
      typename C,
      typename E = T,
      std::enable_if_t<std::is_const_v<E> && !std::is_lvalue_reference_v<C> &&
                           detail::has_data_size<const C&>::value &&
                           !std::is_same_v<detail::remove_cvref_t<C>, span> &&
                           detail::is_qualification_convertible<
                               T,
                               std::remove_pointer_t<decltype(std::declval<const C&>().data())>>::value &&
                           detail::extent_compatible_v<Extent, C> &&
                           !detail::implicit_extent_v<Extent, detail::static_extent_of<C>::value>,
                       int> = 0>
  // NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward)
  constexpr explicit span(C&& container METL_LIFETIME_BOUND) noexcept(
      noexcept(std::declval<const C&>().data()) && noexcept(std::declval<const C&>().size()))
      : storage_(static_cast<const C&>(container).data(), static_cast<const C&>(container).size()) {
    METL_HARDEN(static_cast<const C&>(container).size() == Extent);
  }

  /// Converting constructor between compatible spans (extent/qualification).
  /// @note Explicit from a dynamic span to a fixed one, as std::span's: only
  ///       that direction is checked at run time.
  template <typename U,
            std::size_t N,
            std::enable_if_t<(Extent == dynamic_extent || N == Extent) &&
                                 detail::is_qualification_convertible<T, U>::value,
                             int> = 0>
  constexpr span(const span<U, N>& other) noexcept : storage_(other.data(), other.size()) {}

  template <typename U,
            std::size_t N,
            std::enable_if_t<Extent != dynamic_extent && N == dynamic_extent &&
                                 detail::is_qualification_convertible<T, U>::value,
                             int> = 0>
  constexpr explicit span(const span<U, N>& other) noexcept : storage_(other.data(), other.size()) {
    METL_HARDEN(other.size() == Extent);
  }

  constexpr span(const span&) noexcept = default;
  span& operator=(const span&) noexcept = default;

  /// Returns an iterator to the first element.
  METL_NODISCARD constexpr iterator begin() const noexcept { return storage_.data; }
  /// Returns an iterator one past the last element.
  METL_NODISCARD constexpr iterator end() const noexcept { return storage_.data + size(); }
  METL_NODISCARD constexpr const_iterator cbegin() const noexcept { return storage_.data; }
  METL_NODISCARD constexpr const_iterator cend() const noexcept { return storage_.data + size(); }
  METL_NODISCARD constexpr reverse_iterator rbegin() const noexcept { return reverse_iterator(end()); }
  METL_NODISCARD constexpr reverse_iterator rend() const noexcept { return reverse_iterator(begin()); }
  METL_NODISCARD constexpr const_reverse_iterator crbegin() const noexcept {
    return const_reverse_iterator(cend());
  }
  METL_NODISCARD constexpr const_reverse_iterator crend() const noexcept {
    return const_reverse_iterator(cbegin());
  }

  /// Returns a reference to the first element.
  /// @pre Span is non-empty; asserts and aborts otherwise.
  METL_NODISCARD constexpr reference front() const noexcept {
    METL_ASSERT(size() > 0);
    return storage_.data[0];
  }

  /// Returns a reference to the last element.
  /// @pre Span is non-empty; asserts and aborts otherwise.
  METL_NODISCARD constexpr reference back() const noexcept {
    METL_ASSERT(size() > 0);
    return storage_.data[size() - 1];
  }

  /// Accesses the element at `index`.
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD constexpr reference operator[](size_type index) const noexcept {
    METL_ASSERT(index < size());
    return storage_.data[index];
  }

  /// Returns a pointer to the first element.
  METL_NODISCARD constexpr pointer data() const noexcept { return storage_.data; }
  /// Returns the number of elements in the view.
  METL_NODISCARD constexpr size_type size() const noexcept { return storage_.size; }
  /// Returns the size of the view in bytes.
  METL_NODISCARD constexpr size_type size_bytes() const noexcept {
    return storage_.size * sizeof(element_type);
  }
  /// Returns true if the view is empty.
  METL_NODISCARD constexpr bool empty() const noexcept { return storage_.size == 0; }

  /// Returns a fixed-extent subview of the first `Count` elements.
  /// @pre `Count <= size()`; asserts otherwise.
  template <std::size_t Count>
  METL_NODISCARD constexpr span<element_type, Count> first() const noexcept {
    static_assert(Extent == dynamic_extent || Count <= Extent,
                  "first<Count>(): Count must not exceed Extent");
    METL_HARDEN(Count <= size());
    return span<element_type, Count>(storage_.data, Count);
  }

  /// Returns a fixed-extent subview of the last `Count` elements.
  /// @pre `Count <= size()`; asserts otherwise.
  template <std::size_t Count>
  METL_NODISCARD constexpr span<element_type, Count> last() const noexcept {
    static_assert(Extent == dynamic_extent || Count <= Extent, "last<Count>(): Count must not exceed Extent");
    METL_HARDEN(Count <= size());
    return span<element_type, Count>(storage_.data + (size() - Count), Count);
  }

  /// Returns a subview of `Count` elements starting at `Offset`.
  /// @pre `Offset <= size()` and the requested count fits; asserts otherwise.
  template <std::size_t Offset, std::size_t Count = dynamic_extent>
  METL_NODISCARD constexpr auto subspan() const noexcept
      -> span<element_type,
              (Count != dynamic_extent ? Count
                                       : (Extent != dynamic_extent ? Extent - Offset : dynamic_extent))> {
    static_assert(Extent == dynamic_extent || Offset <= Extent,
                  "subspan<Offset, Count>(): Offset must not exceed Extent");
    static_assert(Count == dynamic_extent || Extent == dynamic_extent || Count <= Extent - Offset,
                  "subspan<Offset, Count>(): Count out of range");
    METL_HARDEN(Offset <= size());
    constexpr std::size_t kResultExtent =
        (Count != dynamic_extent ? Count : (Extent != dynamic_extent ? Extent - Offset : dynamic_extent));
    const size_type actual_count = (Count == dynamic_extent) ? (size() - Offset) : Count;
    METL_HARDEN(actual_count <= (size() - Offset));
    return span<element_type, kResultExtent>(storage_.data + Offset, actual_count);
  }

  /// Returns a dynamic-extent subview of the first `count` elements.
  /// @pre `count <= size()`; asserts otherwise.
  METL_NODISCARD constexpr span<element_type, dynamic_extent> first(size_type count) const noexcept {
    METL_HARDEN(count <= size());
    return span<element_type, dynamic_extent>(storage_.data, count);
  }

  /// Returns a dynamic-extent subview of the last `count` elements.
  /// @pre `count <= size()`; asserts otherwise.
  METL_NODISCARD constexpr span<element_type, dynamic_extent> last(size_type count) const noexcept {
    METL_HARDEN(count <= size());
    return span<element_type, dynamic_extent>(storage_.data + (size() - count), count);
  }

  /// Returns a dynamic-extent subview of `count` elements starting at `offset`.
  /// @pre `offset <= size()` and `count` fits within the remainder; asserts otherwise.
  METL_NODISCARD constexpr span<element_type, dynamic_extent> subspan(
      size_type offset, size_type count = dynamic_extent) const noexcept {
    METL_HARDEN(offset <= size());
    const size_type actual_count = (count == dynamic_extent) ? (size() - offset) : count;
    METL_HARDEN(actual_count <= (size() - offset));
    return span<element_type, dynamic_extent>(storage_.data + offset, actual_count);
  }

 private:
  detail::span_storage<T, Extent> storage_;
};

// Deduction guides (CTAD).
template <typename T, std::size_t N>
span(T (&)[N]) -> span<T, N>;

// A std::array deduces its size as the extent, as std::span's std::array guides
// do; any other container deduces a dynamic extent.
template <typename C>
span(C&) -> span<std::remove_reference_t<decltype(*std::declval<C&>().data())>,
                 detail::static_extent_of<C>::value>;

template <typename C>
span(const C&) -> span<const std::remove_reference_t<decltype(*std::declval<const C&>().data())>,
                       detail::static_extent_of<C>::value>;

template <typename T>
span(T*, std::size_t) -> span<T>;

template <typename T>
span(T*, T*) -> span<T>;

// as_bytes / as_writable_bytes.
namespace detail {
template <std::size_t Extent, std::size_t ElemSize>
struct bytes_extent {
  static constexpr std::size_t value = (Extent == dynamic_extent) ? dynamic_extent : (Extent * ElemSize);
};
}  // namespace detail

/// Reinterprets a span as a read-only view of its underlying bytes.
template <typename T, std::size_t N>
METL_NODISCARD inline span<const std::byte, detail::bytes_extent<N, sizeof(T)>::value> as_bytes(
    span<T, N> s) noexcept {
  return span<const std::byte, detail::bytes_extent<N, sizeof(T)>::value>(
      reinterpret_cast<const std::byte*>(s.data()), s.size_bytes());
}

/// Reinterprets a non-const span as a writable view of its underlying bytes.
template <typename T, std::size_t N, typename = std::enable_if_t<!std::is_const_v<T>>>
METL_NODISCARD inline span<std::byte, detail::bytes_extent<N, sizeof(T)>::value> as_writable_bytes(
    span<T, N> s) noexcept {
  return span<std::byte, detail::bytes_extent<N, sizeof(T)>::value>(reinterpret_cast<std::byte*>(s.data()),
                                                                    s.size_bytes());
}

METL_DETAIL_ABI_END
}  // namespace metl

// A span views storage it does not own, so an iterator from a temporary span is
// still valid, and copying one is cheap: it is a borrowed range and a view, as
// std::span is. Without these, std::ranges::find(get_span(), x) returned
// std::ranges::dangling and views could not take a span by value (#316).
#if defined(__has_include) && (__cplusplus >= 202002L || (defined(_MSVC_LANG) && _MSVC_LANG >= 202002L))
#if __has_include(<ranges>)
#include <ranges>
#endif
#endif
#if defined(__cpp_lib_ranges) && __cpp_lib_ranges >= 201911L
template <typename T, std::size_t Extent>
inline constexpr bool std::ranges::enable_borrowed_range<metl::span<T, Extent>> = true;
template <typename T, std::size_t Extent>
inline constexpr bool std::ranges::enable_view<metl::span<T, Extent>> = true;
#endif
