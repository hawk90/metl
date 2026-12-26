#pragma once

/// @file
/// @brief Progress guarantees for `metl::fixed_vector` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `push_back`, `pop_back`, `emplace_back`, their `try_` forms, `back`, indexing | wait-free, bounded |
///   | one-element `insert`/`emplace` and their `try_` forms | wait-free, at most `size() + 2` moves |
///   | inserting `n` elements, `insert` or `try_insert` | wait-free, at most `n * (size() + 2)` moves |
///   | `erase(pos)`, `erase(first, last)` | wait-free, bounded by `size()` moves |
///   | `erase_if` | wait-free, `size()` calls of the predicate and at most `size()` moves |
///   | `clear`, copy, destructor | wait-free, bounded by `size()` |
///   | `resize`, `try_resize`, `assign`, `try_assign` | wait-free, bounded by `size()` + `n` |
///   | `swap` | wait-free, bounded by the larger `size()` |
///
/// Appending and removing at the end are one construction or destruction plus an
/// index update; they do not depend on `size()`. Inserting or erasing in the middle
/// shifts the tail, so one element costs at most `Capacity + 1` moves of `T`;
/// inserting `n` elements shifts the tail `n` times.
///
/// Single-threaded: this type does not synchronise.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/array_storage.hpp"
#include "metl/detail/capacity_storage.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/detail/copy_move_gate.hpp"
#include "metl/detail/destroy_layer.hpp"
#include "metl/detail/in_use.hpp"
#include "metl/detail/three_way.hpp"
#include "metl/scope_exit.hpp"
#include "metl/span.hpp"
#include "metl/type_traits.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <new>
#include <type_traits>
#include <utility>

// ASan container annotations. The inline buffer is a single object, so the
// unused-capacity tail [size(), capacity()) is poisoned to catch out-of-bounds
// access past size() (à la absl::InlinedVector). Enabled only under
// AddressSanitizer; a no-op otherwise. Uses the manual poison interface.
#if defined(__SANITIZE_ADDRESS__) || METL_HAVE_FEATURE(address_sanitizer)
#define METL_DETAIL_FIXED_VECTOR_ASAN 1
#include <sanitizer/asan_interface.h>
#else
#define METL_DETAIL_FIXED_VECTOR_ASAN 0
#endif

namespace metl {
METL_DETAIL_ABI_BEGIN

namespace detail {

// A C++20 iterator such as views::iota's or views::transform's is a forward
// (even random-access) iterator while its legacy iterator_category says
// input_iterator_tag, because its reference is not a real reference. Asking the
// legacy tag rejected those ranges (#316); from C++20 the concept is asked.
#if defined(__cpp_lib_ranges) && __cpp_lib_ranges >= 201911L
template <typename It>
inline constexpr bool is_forward_iterator_v = std::forward_iterator<It>;

template <typename It>
constexpr auto iterator_distance(It first, It last) {
  return std::ranges::distance(first, last);
}
#else
template <typename It>
inline constexpr bool is_forward_iterator_v =
    std::is_base_of_v<std::forward_iterator_tag, typename std::iterator_traits<It>::iterator_category>;

template <typename It>
constexpr auto iterator_distance(It first, It last) {
  return std::distance(first, last);
}
#endif

}  // namespace detail
namespace detail {
template <typename It>
struct is_reverse_iterator_over_pointer : std::false_type {};
template <typename P>
struct is_reverse_iterator_over_pointer<std::reverse_iterator<P>> : std::is_pointer<P> {};
template <typename It>
inline constexpr bool is_reverse_iterator_over_pointer_v = is_reverse_iterator_over_pointer<It>::value;
}  // namespace detail

namespace detail {

// The elements and size of a fixed_vector: its own class so that the vector's
// destructor can be trivial (detail/destroy_layer.hpp).
//
// The elements live in the base's storage (detail/capacity_storage.hpp, empty at
// Capacity 0): one aligned byte buffer reached as a single T[Capacity] array
// object, so data() + i is in-array arithmetic (the reasoning is in
// detail/array_storage.hpp). array_storage::data() goes through a
// reinterpret_cast, which is never constant-evaluable, so nothing that reaches
// it is constexpr: a constexpr function that can never be constant-evaluated is
// ill-formed, no diagnostic required (S3 in tools/source/check_source_rules.py, #581).
template <typename T, std::size_t Capacity>
class vector_state : capacity_storage<array_storage<T, Capacity>> {
  using storage_holder = capacity_storage<array_storage<T, Capacity>>;
  using size_type = std::size_t;

 public:
  constexpr vector_state() noexcept {
    if (in_constant_evaluation()) {
      this->zero_storage_for_constant_init();
    } else {
      asan_poison_tail_();
    }
  }
#if METL_DETAIL_FIXED_VECTOR_ASAN
  // Unpoison the whole buffer before the storage dies so no stale poison
  // outlives it (which would false-positive when the memory is reused).
  ~vector_state() { asan_unpoison_all_(); }
#else
  ~vector_state() = default;
#endif
  vector_state(const vector_state&) = delete;
  vector_state& operator=(const vector_state&) = delete;
  vector_state(vector_state&&) = delete;
  vector_state& operator=(vector_state&&) = delete;

  void pop_back() noexcept {
    // Hard: an empty pop would destroy data()[-1] and wrap size_ to SIZE_MAX,
    // after which the next push writes far out of bounds.
    METL_HARDEN(size_ > 0);
    METL_DETAIL_REMOVES(*this)
    METL_DETAIL_RUNS(code, *this, removed)
    const tail_guard guard(*this);
    // Shrink first, then destroy: a destructor that calls back into this
    // vector (a handle that unregisters itself) must see the element gone,
    // not destroy it a second time.
    --size_;
    destroy_element(size_);
  }

  void clear() noexcept {
    while (size_ > 0) {
      pop_back();
    }
  }

  using storage_holder::storage;

#if METL_DETAIL_FIXED_VECTOR_ASAN
  // How many element destructors of this vector type are running on this
  // thread. A destructor may re-enter its vector (#190), and a nested removal
  // would poison the tail -- including the slot whose destructor is still on
  // the stack, so a destructor that touched its own members after, say,
  // clear() was reported as a use-after-poison (#321). While any is running,
  // the tail is left for the outermost operation to poison once it returns.
  // Shared by every vector of the type, so a nested operation on a sibling
  // vector also leaves its tail unpoisoned until its next operation: a missed
  // report at worst, never a false one.
  static unsigned& asan_destroying() noexcept {
    static thread_local unsigned depth = 0;
    return depth;
  }

  void destroy_element(size_type index) noexcept {
    ++asan_destroying();
    storage().data()[index].~T();
    --asan_destroying();
  }

  // Poison the unused-capacity tail [size_, Capacity). Rounding in the ASan
  // interface never poisons into the live range [0, size_), so element access
  // and iteration never false-positive.
  void asan_poison_tail_() noexcept {
    if (asan_destroying() != 0) {
      return;
    }
    if (size_ < Capacity) {
      ASAN_POISON_MEMORY_REGION(this->storage().slot(size_), (Capacity - size_) * sizeof(T));
    }
  }
  // Expose the whole buffer while a mutating op rearranges elements internally.
  void asan_unpoison_all_() noexcept {
    if (Capacity != 0) {
      ASAN_UNPOISON_MEMORY_REGION(this->storage().slot(0), Capacity * sizeof(T));
    }
  }
#else
  // No-ops. constexpr so the constexpr default constructor stays constexpr.
  void destroy_element(size_type index) noexcept { storage().data()[index].~T(); }
  constexpr void asan_poison_tail_() noexcept {}
  constexpr void asan_unpoison_all_() noexcept {}
#endif

  // Exposes the whole buffer to a mutator, and poisons the tail on every way
  // out of it, a throw included (#841).
  class tail_guard {
   public:
    explicit tail_guard(vector_state& vector) noexcept : vector_(vector) { vector_.asan_unpoison_all_(); }
    tail_guard(const tail_guard&) = delete;
    tail_guard& operator=(const tail_guard&) = delete;
    tail_guard(tail_guard&&) = delete;
    tail_guard& operator=(tail_guard&&) = delete;
    ~tail_guard() { vector_.asan_poison_tail_(); }

   private:
    vector_state& vector_;
  };

 protected:
  size_type size_ = 0;

 public:
  METL_DETAIL_IN_USE_MEMBER
};

}  // namespace detail

/// Contiguous sequence container with a compile-time FIXED capacity.
///
/// Stores up to `Capacity` elements inline; performs NO heap allocation.
/// Overflowing the capacity (via push_back/emplace_back/insert/resize/assign)
/// asserts and aborts by default; use the `try_*` variants for a non-asserting,
/// bool-returning path. Not thread-safe.
///
/// @par Iterator invalidation
/// The storage is inline and never reallocates, so -- unlike `std::vector` --
/// adding at the back (`push_back`, `emplace_back`, a growing `resize`)
/// invalidates only `end()`. `insert`/`emplace` at a position and `erase` shift
/// the elements at and after that position, invalidating iterators, pointers
/// and references to them; those before it stay valid. `pop_back` and a
/// shrinking `resize` invalidate the elements they remove and `end()`, and
/// `clear` and `assign` invalidate all. `swap` exchanges values in place: an iterator keeps
/// its position, and positions past the new size are invalid.
///
/// @par Exceptions
/// If an element's move or `erase_if`'s predicate throws while elements are being
/// shifted, the vector stays valid and nothing leaks, but some elements may be
/// moved-from and the size may have changed.
///
/// @tparam T Element type.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
template <typename T, std::size_t Capacity>
// The copy and move operations are the gated ones below, which clang-tidy does not
// recognize as such (detail/copy_move_gate.hpp).
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class fixed_vector
    : detail::destroy_layer<detail::vector_state<T, Capacity>, std::is_trivially_destructible_v<T>> {
  static_assert(std::is_object_v<T> && !std::is_array_v<T>, METL_DETAIL_OBJECT_TYPE_MESSAGE);

  using state_base = detail::vector_state<T, Capacity>;
  using state_base::asan_unpoison_all_;
  using state_base::destroy_element;
  using state_base::size_;
  using typename state_base::tail_guard;

 public:
  using value_type = T;
  using size_type = std::size_t;
  using difference_type = std::ptrdiff_t;
  using reference = T&;
  using const_reference = const T&;
  using pointer = T*;
  using const_pointer = const T*;
  using iterator = T*;
  using const_iterator = const T*;
  using reverse_iterator = std::reverse_iterator<iterator>;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;

  /// Constructs an empty vector.
  /// Constant-initialized at namespace scope since C++20 (see
  /// detail/constant_init.hpp); a local one stores nothing to the buffer.
  // Not `= default`: value-initialization would then zero the whole buffer.
  // NOLINTNEXTLINE(modernize-use-equals-default,hicpp-use-equals-default)
  constexpr fixed_vector() noexcept {}

  // Element-inserting constructors delegate to the empty constructor first.
  // Once it returns the object is fully constructed, so if copying or moving
  // an element throws part-way, the destructor runs and destroys exactly the
  // elements already inserted; nothing leaks.
  /// Copy-constructs by copying each element of `other`.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  fixed_vector(detail::gated_param<std::is_copy_constructible_v<T>, const fixed_vector&, 0> other)
      : fixed_vector() {
    METL_DETAIL_READS(seen, other)
    for (const auto& value : other) {
      emplace_back(value);
      METL_DETAIL_READ(seen, other)
    }
  }

  /// Move-constructs by moving each element out of `other`, leaving it valid but
  /// unspecified.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  fixed_vector(detail::gated_param<std::is_move_constructible_v<T>, fixed_vector&&, 1> other) noexcept(
      std::is_nothrow_move_constructible_v<T>)
      : fixed_vector() {
    {
      METL_DETAIL_RUNS(code, other, any)
      for (auto& value : other) {
        emplace_back(static_cast<T&&>(value));
      }
    }
    other.clear();
  }

  /// Constructs from an initializer list.
  /// @pre `il.size() <= Capacity` (asserts otherwise).
  fixed_vector(std::initializer_list<T> il) : fixed_vector() {
    METL_ASSERT(il.size() <= Capacity);
    for (const auto& value : il) {
      emplace_back(value);
    }
  }

  /// Destroys every element; trivial when `T`'s destructor is (#271).
  ~fixed_vector() = default;

  fixed_vector& operator=(
      detail::gated_param<std::is_copy_constructible_v<T>, const fixed_vector&, 2> other) {
    if (this == &other) {
      return *this;
    }

    clear();
    METL_DETAIL_READS(seen, other)
    for (const auto& value : other) {
      emplace_back(value);
      METL_DETAIL_READ(seen, other)
    }

    return *this;
  }

  /// Move-assigns by moving each element out of `other`, leaving it valid but
  /// unspecified. Every pointer into `other` is invalidated, unlike with `std::vector`.
  fixed_vector& operator=(detail::gated_param<std::is_move_constructible_v<T>, fixed_vector&&, 3>
                              other) noexcept(std::is_nothrow_move_constructible_v<T>) {
    if (this == &other) {
      return *this;
    }

    clear();
    {
      METL_DETAIL_RUNS(code, other, any)
      for (auto& value : other) {
        emplace_back(static_cast<T&&>(value));
      }
    }
    other.clear();

    return *this;
  }

  /// Returns an iterator to the first element.
  METL_NODISCARD iterator begin() noexcept { return data(); }
  METL_NODISCARD const_iterator begin() const noexcept { return data(); }
  METL_NODISCARD const_iterator cbegin() const noexcept { return data(); }

  /// Returns an iterator one past the last element.
  METL_NODISCARD iterator end() noexcept { return data() + size_; }
  METL_NODISCARD const_iterator end() const noexcept { return data() + size_; }
  METL_NODISCARD const_iterator cend() const noexcept { return data() + size_; }

  /// Returns a reverse iterator to the last element.
  METL_NODISCARD reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  METL_NODISCARD const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  METL_NODISCARD const_reverse_iterator crbegin() const noexcept { return const_reverse_iterator(end()); }

  /// Returns a reverse iterator one before the first element.
  METL_NODISCARD reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  METL_NODISCARD const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
  METL_NODISCARD const_reverse_iterator crend() const noexcept { return const_reverse_iterator(begin()); }

  /// Returns a pointer to the underlying contiguous element storage.
  /// @note A pointer into one `T[Capacity]` array object, so `data() + i` is
  ///       well-defined for every `i <= Capacity` (see detail/array_storage.hpp).
  METL_NODISCARD pointer data() noexcept { return this->storage().data(); }
  METL_NODISCARD const_pointer data() const noexcept { return this->storage().data(); }

  /// Returns true if the vector holds no elements.
  METL_NODISCARD constexpr bool empty() const noexcept { return size_ == 0; }
  /// Returns true if the vector has reached its fixed capacity.
  METL_NODISCARD constexpr bool full() const noexcept { return size_ == Capacity; }
  /// Returns the number of elements currently stored.
  METL_NODISCARD constexpr size_type size() const noexcept { return size_; }
  /// Returns the fixed capacity (`Capacity`).
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }
  /// Returns the fixed capacity (`Capacity`); always equal to capacity().
  METL_NODISCARD constexpr size_type max_size() const noexcept { return Capacity; }
  /// Returns the number of bytes occupied by the current elements.
  METL_NODISCARD constexpr size_type size_bytes() const noexcept { return size_ * sizeof(T); }

  /// Accesses the element at `index`.
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD reference operator[](size_type index) noexcept {
    METL_ASSERT(index < size_);
    return data()[index];
  }

  /// Accesses the element at `index`.
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD const_reference operator[](size_type index) const noexcept {
    METL_ASSERT(index < size_);
    return data()[index];
  }

  /// Accesses the element at `index`. Unlike std::vector::at, does NOT throw
  /// std::out_of_range: an out-of-range index asserts and aborts by default.
  /// @pre `index < size()`.
  METL_NODISCARD reference at(size_type index) noexcept {
    METL_ASSERT(index < size_);
    return data()[index];
  }

  /// Accesses the element at `index`. Unlike std::vector::at, does NOT throw
  /// std::out_of_range: an out-of-range index asserts and aborts by default.
  /// @pre `index < size()`.
  METL_NODISCARD const_reference at(size_type index) const noexcept {
    METL_ASSERT(index < size_);
    return data()[index];
  }

  /// Returns a reference to the first element.
  /// @pre Container is non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference front() noexcept {
    METL_ASSERT(size_ > 0);
    return data()[0];
  }

  /// Returns a reference to the first element.
  /// @pre Container is non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference front() const noexcept {
    METL_ASSERT(size_ > 0);
    return data()[0];
  }

  /// Returns a reference to the last element.
  /// @pre Container is non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference back() noexcept {
    METL_ASSERT(size_ > 0);
    return data()[size_ - 1];
  }

  /// Returns a reference to the last element.
  /// @pre Container is non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference back() const noexcept {
    METL_ASSERT(size_ > 0);
    return data()[size_ - 1];
  }

  /// Constructs an element in place at the back if there is room.
  /// @return true on success; false if the container is full (no assert).
  /// @note `T`'s constructor must not use this container (docs/CHOOSING.md, "What
  ///       an element may do while a container works on it").
  template <typename... Args>
  METL_NODISCARD bool try_emplace_back(Args&&... args) {
    if (full()) {
      return false;
    }

    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    const tail_guard guard(*this);
    // Claim the slot before T's constructor runs: a constructor that pushes
    // into this vector then gets the next slot instead of this one. Undone if
    // the constructor throws. A constructor that pushed and then threw left a
    // live element above the unconstructed slot, which cannot be undone
    // without moving it (#638).
    const size_type index = size_++;
    auto undo = make_scope_exit([this, index]() noexcept {
      METL_HARDEN(size_ == index + 1);
      --size_;
    });
    ::new (static_cast<void*>(slot_(index))) T(std::forward<Args>(args)...);
    undo.release();
    return true;
  }

  /// Constructs an element in place at the back and returns a reference to it.
  /// @pre Container is not full; overflow asserts and aborts. Use
  /// try_emplace_back for a non-asserting path.
  template <typename... Args>
  reference emplace_back(Args&&... args) {
    // Where the element will be built, taken before T's constructor runs: if
    // that constructor pushes into this vector, back() is the inner element.
    const size_type index = size_;
    const bool inserted = try_emplace_back(std::forward<Args>(args)...);
    METL_ASSERT(inserted);
    if (!inserted) {
      // With METL_ASSERT stripped, a full vector returns its last element -- in
      // bounds, unless Capacity is 0 and back() would be data()[SIZE_MAX].
      METL_HARDEN(size_ > 0);
      return back();
    }
    return data()[index];
  }

  /// Appends a copy of `value` if there is room; returns false when full.
  METL_NODISCARD bool try_push_back(const T& value) { return try_emplace_back(value); }
  /// Appends `value` by move if there is room; returns false when full.
  METL_NODISCARD bool try_push_back(T&& value) { return try_emplace_back(static_cast<T&&>(value)); }

  /// Appends a copy of `value`.
  /// @pre Container is not full; overflow asserts and aborts.
  reference push_back(const T& value) { return emplace_back(value); }
  /// Appends `value` by move.
  /// @pre Container is not full; overflow asserts and aborts.
  reference push_back(T&& value) { return emplace_back(static_cast<T&&>(value)); }

  /// Removes the last element.
  /// @note The element leaves the container before its destructor runs, which may
  ///       remove others but not insert (docs/CHOOSING.md, "What an element may do
  ///       while a container works on it").
  /// @pre Container is non-empty; asserts and aborts otherwise.
  void pop_back() noexcept { state_base::pop_back(); }

  /// Destroys all elements, leaving size() == 0.
  void clear() noexcept { state_base::clear(); }

  /// Inserts a copy of `value` before `pos` if there is room.
  /// @return true on success; false if the container is full (contents unchanged).
  /// @pre `pos` in [begin(), end()]; a bad iterator is still a programming error
  ///      and asserts. Only the capacity failure is recoverable.
  /// @note Returns `bool`, like every sequence container's `try_` form (docs/SCOPE.md):
  ///       an iterator cannot mark failure, because an empty count or range insert
  ///       at `end()` succeeds and also yields `end()`. Use `insert` for the iterator.
  METL_NODISCARD bool try_insert(const_iterator pos, const T& value) { return try_emplace(pos, value); }

  /// Inserts `value` (by move) before `pos` if there is room.
  /// @return true on success; false if the container is full (contents unchanged;
  ///         `value` is not moved from).
  // `std::move`, not `static_cast<T&&>`: clang-tidy's rvalue-reference-param-not-moved
  // recognises only the named form.
  METL_NODISCARD bool try_insert(const_iterator pos, T&& value) { return try_emplace(pos, std::move(value)); }

  /// Constructs an element in place before `pos` if there is room.
  /// @return true on success; false if the container is full (contents unchanged).
  template <typename... Args>
  METL_NODISCARD bool try_emplace(const_iterator pos, Args&&... args) {
    METL_HARDEN(pos >= begin() && pos <= end());
    if (size_ == Capacity) {
      return false;
    }
    (void)emplace(pos, std::forward<Args>(args)...);
    return true;
  }

  /// Inserts `n` copies of `value` before `pos` if they all fit.
  /// @return true on success, including `n == 0`; false if they do not fit
  ///         (contents unchanged — this is all-or-nothing, never partial).
  METL_NODISCARD bool try_insert(const_iterator pos, size_type n, const T& value) {
    METL_HARDEN(pos >= begin() && pos <= end());
    if (n > Capacity - size_) {
      return false;
    }
    (void)insert(pos, n, value);
    return true;
  }

  /// Inserts the elements in [first, last) before `pos` if they all fit.
  /// @return true on success, including an empty range; false if they do not fit
  ///         (contents unchanged).
  /// @pre [first, last) is not a range of this vector, as for
  ///      `insert(pos, first, last)`.
  /// @note Forward iterators only. "Contents unchanged on failure" requires knowing
  ///       the length before writing anything, and a single-pass input iterator
  ///       cannot be measured without consuming it. Use the asserting `insert`, or
  ///       stage into a `fixed_vector` first.
  template <typename It, typename = std::enable_if_t<!std::is_integral_v<It>>>
  METL_NODISCARD bool try_insert(const_iterator pos, It first, It last) {
    static_assert(detail::is_forward_iterator_v<It>,
                  "try_insert requires a forward iterator: the range must be measurable "
                  "before anything is written, so that a failure leaves contents unchanged");
    METL_HARDEN(pos >= begin() && pos <= end());
    if (static_cast<size_type>(detail::iterator_distance(first, last)) > Capacity - size_) {
      return false;
    }
    (void)insert(pos, first, last);
    return true;
  }

  /// Inserts a copy of `value` before `pos`.
  /// @pre `pos` in [begin(), end()] and container is not full; asserts otherwise.
  iterator insert(const_iterator pos, const T& value) { return emplace(pos, value); }

  /// Inserts `value` (by move) before `pos`.
  /// @pre `pos` in [begin(), end()] and container is not full; asserts otherwise.
  iterator insert(const_iterator pos, T&& value) { return emplace(pos, static_cast<T&&>(value)); }

  /// Constructs an element in place before `pos`, shifting later elements right.
  /// @return Iterator to the newly inserted element.
  /// @pre `pos` in [begin(), end()] and container is not full; asserts otherwise.
  /// @pre Before end(), the element's constructor does not insert into or remove
  ///      from this vector; that aborts at every hardening level (#839).
  template <typename... Args>
  iterator emplace(const_iterator pos, Args&&... args) {
    METL_HARDEN(pos >= begin() && pos <= end());
    // METL_HARDEN, not METL_ASSERT: on a full vector the shift below writes one
    // past the storage, so stripping this check turns a precondition violation
    // into memory corruption.
    METL_HARDEN(size_ < Capacity);
    const size_type index = static_cast<size_type>(pos - begin());
    if (index == size_) {
      emplace_back(std::forward<Args>(args)...);
      return begin() + index;
    }
    // Build the new value before shifting: `args` may refer to an element of
    // this vector (`v.insert(v.begin(), v[0])`), which the shift moves from.
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    const size_type size_before = size_;
    T value(std::forward<Args>(args)...);
    METL_HARDEN(size_ == size_before);
    const tail_guard guard(*this);
    // Construct new element at end via move of last, then shift right.
    ::new (static_cast<void*>(slot_(size_))) T(static_cast<T&&>(data()[size_ - 1]));
    ++size_;
    for (size_type i = size_ - 2; i > index; --i) {
      data()[i] = static_cast<T&&>(data()[i - 1]);
    }
    data()[index] = static_cast<T&&>(value);
    return begin() + index;
  }

  /// Inserts `n` copies of `value` before `pos`.
  /// @pre `pos` in [begin(), end()] and `size() + n <= Capacity`; asserts otherwise.
  /// @pre No destructor it runs removes elements, as for `insert(pos, first, last)`.
  iterator insert(const_iterator pos, size_type n, const T& value) {
    METL_HARDEN(pos >= begin() && pos <= end());
    // Written as a subtraction, not `size_ + n <= Capacity`: the sum overflows for
    // a large `n` and would wrap into a passing assert.
    METL_ASSERT(n <= Capacity - size_);
    const size_type index = static_cast<size_type>(pos - begin());
    if (n == 0) {
      return begin() + index;
    }
    // Copy once up front: `value` may refer to an element of this vector, and
    // each emplace below shifts it, so re-reading it would copy a neighbour.
    const T copy(value);
    for (size_type i = 0; i < n; ++i) {
      emplace(begin() + index + i, copy);
    }
    return begin() + index;
  }

  /// Inserts the elements in [first, last) before `pos`.
  /// @pre `pos` in [begin(), end()] and the range fits in the remaining capacity.
  /// @pre [first, last) is not a range of this vector -- it is shifted before
  ///      it is read (std::vector has the same precondition).
  ///      Checked: a range of this vector's own pointers or reverse iterators
  ///      asserts instead of silently copying moved-from elements.
  ///      Copy it out first.
  /// @pre A destructor run by the insert does not remove elements from this vector.
  ///      The elements go in one at a time, and a `T` without a move constructor
  ///      ends a temporary copy at each step. If that empties the vector, the next
  ///      position is past end(), which stops at METL_HARDEN (#816).
  template <typename It, typename = std::enable_if_t<!std::is_integral_v<It>>>
  iterator insert(const_iterator pos, It first, It last) {
    METL_HARDEN(pos >= begin() && pos <= end());
    METL_ASSERT(!aliases_own_storage(first, last));
    const size_type index = static_cast<size_type>(pos - begin());
    iterator out = begin() + index;
    size_type offset = 0;
    for (It it = first; it != last; ++it) {
      emplace(begin() + index + offset, *it);
      ++offset;
    }
    return out;
  }

  /// Removes the element at `pos`, shifting later elements left.
  /// @return Iterator to the element after the erased one; end() if the
  ///         destructor it ran left no element there.
  /// @pre `pos` in [begin(), end()); asserts otherwise.
  iterator erase(const_iterator pos) noexcept(std::is_nothrow_move_assignable_v<T>) {
    METL_HARDEN(pos >= begin() && pos < end());
    const size_type index = static_cast<size_type>(pos - begin());
    METL_DETAIL_REMOVES(*this)
    METL_DETAIL_RUNS(code, *this, any)
    const tail_guard guard(*this);
    for (size_type i = index; i + 1 < size_; ++i) {
      data()[i] = static_cast<T&&>(data()[i + 1]);
    }
    --size_;  // shrink first, as in pop_back
    METL_DETAIL_RUNS_NOW(code, removed)
    destroy_element(size_);
    return position_after_erase(index);
  }

  /// Removes the elements in [first, last), shifting later elements left.
  /// @return Iterator to the element after the last erased one; end() if a
  ///         destructor it ran left no element there.
  /// @pre `begin() <= first <= last <= end()`; asserts otherwise.
  iterator erase(const_iterator first, const_iterator last) noexcept(std::is_nothrow_move_assignable_v<T>) {
    METL_HARDEN(first >= begin() && last <= end() && first <= last);
    const size_type first_index = static_cast<size_type>(first - begin());
    const size_type last_index = static_cast<size_type>(last - begin());
    const size_type erase_count = last_index - first_index;
    if (erase_count == 0) {
      return begin() + first_index;
    }
    METL_DETAIL_REMOVES(*this)
    METL_DETAIL_RUNS(code, *this, any)
    const tail_guard guard(*this);
    for (size_type i = last_index; i < size_; ++i) {
      data()[i - erase_count] = static_cast<T&&>(data()[i]);
    }
    const size_type old_size = size_;
    size_ -= erase_count;  // shrink first, as in pop_back
    METL_DETAIL_RUNS_NOW(code, removed)
    for (size_type i = size_; i < old_size; ++i) {
      destroy_element(i);
    }
    return position_after_erase(first_index);
  }

  /// Resizes to `n` elements if `n` fits, default-constructing or removing from the back.
  /// @return true on success; false if `n > capacity()` (contents unchanged).
  METL_NODISCARD bool try_resize(size_type n) {
    if (n > Capacity) {
      return false;
    }
    resize(n);
    return true;
  }

  /// Resizes to `n` elements if `n` fits, appending copies of `value` when growing.
  /// @return true on success; false if `n > capacity()` (contents unchanged).
  METL_NODISCARD bool try_resize(size_type n, const T& value) {
    if (n > Capacity) {
      return false;
    }
    resize(n, value);
    return true;
  }

  /// Replaces the contents with `n` copies of `value` if they fit.
  /// @return true on success; false if `n > capacity()` (contents unchanged — the
  ///         check happens before the existing elements are destroyed).
  METL_NODISCARD bool try_assign(size_type n, const T& value) {
    if (n > Capacity) {
      return false;
    }
    assign(n, value);
    return true;
  }

  /// Replaces the contents with the elements in [first, last) if they fit.
  /// @return true on success; false if the range does not fit (contents unchanged).
  /// @pre [first, last) is not a range of this vector, as for
  ///      `insert(pos, first, last)`.
  /// @note Forward iterators only, for the reason given on `try_insert`.
  template <typename It, typename = std::enable_if_t<!std::is_integral_v<It>>>
  METL_NODISCARD bool try_assign(It first, It last) {
    static_assert(detail::is_forward_iterator_v<It>,
                  "try_assign requires a forward iterator: the range must be measurable "
                  "before anything is written, so that a failure leaves contents unchanged");
    if (static_cast<size_type>(detail::iterator_distance(first, last)) > Capacity) {
      return false;
    }
    assign(first, last);
    return true;
  }

  /// Resizes to `n` elements, default-constructing or removing from the back.
  /// @pre `n <= Capacity`; asserts otherwise.
  void resize(size_type n) {
    METL_HARDEN(n <= Capacity);
    if (n < size_) {
      while (size_ > n) {
        pop_back();
      }
    } else {
      while (size_ < n) {
        emplace_back();
      }
    }
  }

  /// Resizes to `n` elements, appending copies of `value` when growing.
  /// @pre `n <= Capacity`; asserts otherwise.
  void resize(size_type n, const T& value) {
    METL_HARDEN(n <= Capacity);
    if (n < size_) {
      while (size_ > n) {
        pop_back();
      }
    } else {
      while (size_ < n) {
        emplace_back(value);
      }
    }
  }

  /// Replaces the contents with `n` copies of `value`.
  /// @pre `n <= Capacity`; asserts otherwise.
  void assign(size_type n, const T& value) {
    METL_ASSERT(n <= Capacity);
    // Copy first: `value` may be an element of this vector (`v.assign(3, v[0])`),
    // which clear() destroys -- every copy then read a dead object.
    const T copy(value);
    clear();
    for (size_type i = 0; i < n; ++i) {
      emplace_back(copy);
    }
  }

  /// Replaces the contents with the elements in [first, last).
  /// @pre The range fits within `Capacity`; asserts otherwise.
  /// @pre [first, last) is not a range of this vector -- it is cleared before
  ///      it is read. Checked as for `insert(pos, first, last)`.
  template <typename It, typename = std::enable_if_t<!std::is_integral_v<It>>>
  void assign(It first, It last) {
    METL_HARDEN(!aliases_own_storage(first, last));
    clear();
    for (It it = first; it != last; ++it) {
      METL_ASSERT(size_ < Capacity);
      emplace_back(*it);
    }
  }

  /// Swaps contents with `other` element by element: the elements both hold are
  /// swapped in place, and the longer one's remaining elements are moved across.
  /// @note If an element's move or swap throws, both stay valid, holding
  ///       elements of either, and nothing leaks.
  void swap(fixed_vector& other) noexcept(std::is_nothrow_move_constructible_v<T> &&
                                          std::is_nothrow_swappable_v<T>) {
    if (this == &other) {
      return;
    }
    // Both buffers are written past their current sizes below, so expose the
    // full capacity of each for the duration of the swap.
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_INSERTS(other)
    METL_DETAIL_RUNS(code, *this, any)
    METL_DETAIL_RUNS(other_code, other, any)
    const tail_guard guard(*this);
    const tail_guard other_guard(other);
    using std::swap;
    // Both sizes are read again each time: the temporary a swap may use has a
    // destructor, and that may remove elements.
    for (size_type i = 0; i < size_ && i < other.size_; ++i) {
      swap(data()[i], other.data()[i]);
    }
    if (size_ != other.size_) {
      fixed_vector& shorter = (size_ < other.size_) ? *this : other;
      fixed_vector& longer = (size_ < other.size_) ? other : *this;
      const size_type old_shorter = shorter.size_;
      // Again: a destructor above that removed an element poisoned the tail.
      shorter.asan_unpoison_all_();
      // Move the tail across one element at a time, counting each into
      // `shorter.size_` as soon as it exists. A throwing move then leaves each
      // vector owning exactly the objects it holds; counting only after the
      // loop would leak every element moved before the throw.
      for (size_type i = old_shorter; i < longer.size_; ++i) {
        ::new (static_cast<void*>(shorter.slot_(i))) T(static_cast<T&&>(longer.data()[i]));
        ++shorter.size_;
      }
      while (longer.size_ > old_shorter) {
        --longer.size_;  // shrink first, then destroy, as in pop_back
        longer.destroy_element(longer.size_);
      }
    }
  }

  /// Returns a span viewing the current elements [0, size()).
  METL_NODISCARD span<T> as_span() noexcept { return span<T>(data(), size_); }
  /// Returns a read-only span viewing the current elements [0, size()).
  METL_NODISCARD span<const T> as_span() const noexcept { return span<const T>(data(), size_); }

 protected:
  // Destroys all elements, reporting none from the start. For an owner that
  // keeps its elements in an order a throw has just broken (fixed_priority_queue):
  // clear() would show the broken rest to each destructor.
  void discard_elements() noexcept {
    METL_DETAIL_RUNS(code, *this, removed)
    const tail_guard guard(*this);
    size_type left = size_;
    size_ = 0;
    while (left > 0) {
      --left;
      destroy_element(left);
    }
  }

 private:
  void* slot_(size_type index) noexcept {
    if constexpr (Capacity == 0) {
      // No element is ever stored, so no slot is ever reached, not even by a
      // push past `size_ == Capacity` (METL_DETAIL_NO_SLOT_IS_REACHED).
      METL_DETAIL_NO_SLOT_IS_REACHED();
    }
    return this->storage().slot(index);
  }

  // Whether [first, last) starts inside this vector's storage -- the self-range
  // that insert and assign cannot read correctly. Recognises pointers (this
  // vector's own iterator type) and reverse iterators over them. Another adaptor
  // over them, such as std::move_iterator, is not detected and answers false.
  // Compared as integers, like object_pool::index_of, because relational `<` on
  // pointers that may not share an array is unspecified.
  template <typename It>
  METL_NODISCARD bool aliases_own_storage(It first, It last) const noexcept {
    if constexpr (std::is_pointer_v<It> && std::is_same_v<std::remove_cv_t<std::remove_pointer_t<It>>, T>) {
      if (first == last) {
        return false;
      }
      const auto begin_address = reinterpret_cast<std::uintptr_t>(data());
      const auto end_address = reinterpret_cast<std::uintptr_t>(data() + Capacity);
      const auto first_address = reinterpret_cast<std::uintptr_t>(first);
      return first_address >= begin_address && first_address < end_address;
    } else if constexpr (detail::is_reverse_iterator_over_pointer_v<It>) {
      return aliases_own_storage(last.base(), first.base());
    } else {
      (void)first;
      (void)last;
      return false;
    }
  }

  // A destructor run by an erase may have removed more; never past the end. A
  // trivial destructor cannot, and pays nothing.
  iterator position_after_erase(size_type index) noexcept {
    if constexpr (std::is_trivially_destructible_v<T>) {
      return begin() + index;
    } else {
      return begin() + (index < size_ ? index : size_);
    }
  }

 public:
  METL_DETAIL_IN_USE_FROM(state_base)
};

/// Returns true if both vectors have the same size and equal elements.
template <typename T, std::size_t N1, std::size_t N2>
inline bool operator==(const fixed_vector<T, N1>& lhs, const fixed_vector<T, N2>& rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (std::size_t i = 0; i < lhs.size(); ++i) {
    const bool same = static_cast<bool>(METL_DETAIL_COMPARES(lhs, rhs, lhs[i] == rhs[i]));
    if (!same) {
      return false;
    }
  }
  return true;
}

/// Returns true if the vectors differ in size or any element.
template <typename T, std::size_t N1, std::size_t N2>
inline bool operator!=(const fixed_vector<T, N1>& lhs, const fixed_vector<T, N2>& rhs) {
  return !(lhs == rhs);
}

#if METL_DETAIL_HAS_THREE_WAY
// clang-format off
/// Three-way lexicographic comparison (C++20), as std::vector's: the elements'
/// own <=>, or an ordering built from their <.
template <typename T, std::size_t N1, std::size_t N2>
inline detail::synth_three_way_result<T> operator<=>(const fixed_vector<T, N1>& lhs,
                                                        const fixed_vector<T, N2>& rhs) {
  const std::size_t n = (lhs.size() < rhs.size()) ? lhs.size() : rhs.size();
  for (std::size_t i = 0; i < n; ++i) {
    if (const auto order = METL_DETAIL_COMPARES(lhs, rhs, detail::synth_three_way(lhs[i], rhs[i])); std::is_neq(order)) {
      return order;
    }
  }
  return lhs.size() <=> rhs.size();
}
// clang-format on
#endif

/// Lexicographically compares two vectors.
template <typename T, std::size_t N1, std::size_t N2>
inline bool operator<(const fixed_vector<T, N1>& lhs, const fixed_vector<T, N2>& rhs) {
  const std::size_t n = (lhs.size() < rhs.size()) ? lhs.size() : rhs.size();
  for (std::size_t i = 0; i < n; ++i) {
    const bool less = static_cast<bool>(METL_DETAIL_COMPARES(lhs, rhs, lhs[i] < rhs[i]));
    if (less) {
      return true;
    }
    const bool greater = static_cast<bool>(METL_DETAIL_COMPARES(lhs, rhs, rhs[i] < lhs[i]));
    if (greater) {
      return false;
    }
  }
  return lhs.size() < rhs.size();
}

/// Lexicographically compares two vectors.
template <typename T, std::size_t N1, std::size_t N2>
inline bool operator>(const fixed_vector<T, N1>& lhs, const fixed_vector<T, N2>& rhs) {
  return rhs < lhs;
}

/// Lexicographically compares two vectors.
template <typename T, std::size_t N1, std::size_t N2>
inline bool operator<=(const fixed_vector<T, N1>& lhs, const fixed_vector<T, N2>& rhs) {
  return !(rhs < lhs);
}

/// Lexicographically compares two vectors.
template <typename T, std::size_t N1, std::size_t N2>
inline bool operator>=(const fixed_vector<T, N1>& lhs, const fixed_vector<T, N2>& rhs) {
  return !(lhs < rhs);
}

/// Swaps the contents of two vectors of the same type and capacity.
/// Declared only for a swappable `T`, as the other containers' free `swap`s are.
template <typename T, std::size_t N, std::enable_if_t<std::is_swappable_v<T>, int> = 0>
inline void swap(fixed_vector<T, N>& a, fixed_vector<T, N>& b) noexcept(noexcept(a.swap(b))) {
  a.swap(b);
}

/// Removes every element of `v` for which `pred` returns true.
/// @return The number of elements removed.
/// @warning `pred` must neither modify nor read `v`: the elements are being moved
///          together while it runs.
template <typename T, std::size_t N, typename Pred>
typename fixed_vector<T, N>::size_type erase_if(fixed_vector<T, N>& v, Pred pred) {
  using size_type = typename fixed_vector<T, N>::size_type;
  size_type write = 0;
  const size_type old_size = v.size();
  {
    METL_DETAIL_REMOVES(v)
    METL_DETAIL_RUNS(code, v, any)
    for (size_type read = 0; read < old_size; ++read) {
      if (!pred(v[read])) {
        if (write != read) {
          v[write] = static_cast<T&&>(v[read]);
        }
        ++write;
      }
    }
  }
  const size_type removed = old_size - write;
  while (v.size() > write) {
    v.pop_back();
  }
  return removed;
}

METL_DETAIL_ABI_END
}  // namespace metl
