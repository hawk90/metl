#pragma once

/// @file
/// @brief Shared ring-buffer core for `metl::ring_buffer` and `metl::fixed_deque`.
///
/// Both containers are fixed-capacity circular buffers over an inline
/// `array_storage<T, Capacity>` with `head_`/`size_` bookkeeping. `detail::ring_core`
/// holds that storage and implements every operation the two share verbatim:
/// element access (`front`/`back`/`at`/`operator[]`), `size`/`empty`/`full`,
/// iterators (`begin`/`end` and their const and reverse forms), `as_spans`, back insertion
/// (`try_emplace_back`/`emplace_back`/`try_push_back`/`push_back`), front
/// removal (`pop_front`), `clear`, `capacity`, and value-semantic copy/move.
///
/// `ring_buffer` adds `push_overwrite`, and `fixed_deque` makes the protected
/// front insertion and back removal (`emplace_front`, `pop_back`) public. The
/// indices are private: only this class changes them. The class itself is internal;
/// its public members are part of the two containers' interface.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/array_storage.hpp"
#include "metl/detail/capacity_storage.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/detail/copy_move_gate.hpp"
#include "metl/detail/destroy_layer.hpp"
#include "metl/detail/in_use.hpp"
#include "metl/scope_exit.hpp"
#include "metl/span.hpp"
#include "metl/type_traits.hpp"

#include <cstddef>
#include <iterator>
#include <new>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// Random-access iterator over a ring's LOGICAL order (front first).
///
/// Holds a container pointer and a logical index rather than a raw `T*`, because
/// a ring's elements are not contiguous: the sequence wraps, so pointer
/// arithmetic over the storage array would walk out of the live range and into
/// unconstructed slots. Indices go through the container's existing
/// `physical_index` mapping, so the iterator cannot disagree with `at()` about
/// where an element lives — there is one mapping, not two.
///
/// Random access rather than bidirectional: the underlying `at()` is already
/// O(1), so the stronger category costs nothing and lets the standard algorithms
/// that need it work on a deque.
///
/// @tparam Container The ring type (const-qualified for a const_iterator).
/// @tparam Reference `T&` or `const T&`.
/// @tparam Pointer `T*` or `const T*`.
template <typename Container, typename Reference, typename Pointer>
class ring_iterator {
 public:
  using iterator_category = std::random_access_iterator_tag;
  using value_type = std::remove_cv_t<std::remove_reference_t<Reference>>;
  using difference_type = std::ptrdiff_t;
  using reference = Reference;
  using pointer = Pointer;

  constexpr ring_iterator() noexcept : container_(nullptr), index_(0) {}
  constexpr ring_iterator(Container* container, std::size_t index) noexcept
      : container_(container), index_(index) {}

  /// Converts a mutable iterator to a const one; the reverse does not compile.
  template <typename OtherContainer,
            typename OtherReference,
            typename OtherPointer,
            typename = std::enable_if_t<std::is_convertible_v<OtherContainer*, Container*>>>
  constexpr ring_iterator(const ring_iterator<OtherContainer, OtherReference, OtherPointer>& other) noexcept
      : container_(other.container()), index_(other.index()) {}

  METL_NODISCARD reference operator*() const noexcept { return container_->at(index_); }
  METL_NODISCARD pointer operator->() const noexcept { return detail::addressof(container_->at(index_)); }
  METL_NODISCARD reference operator[](difference_type n) const noexcept {
    return container_->at(index_ + static_cast<std::size_t>(n));
  }

  ring_iterator& operator++() noexcept {
    ++index_;
    return *this;
  }
  ring_iterator operator++(int) noexcept {
    ring_iterator copy = *this;
    ++index_;
    return copy;
  }
  ring_iterator& operator--() noexcept {
    --index_;
    return *this;
  }
  ring_iterator operator--(int) noexcept {
    ring_iterator copy = *this;
    --index_;
    return copy;
  }

  ring_iterator& operator+=(difference_type n) noexcept {
    index_ = static_cast<std::size_t>(static_cast<difference_type>(index_) + n);
    return *this;
  }
  ring_iterator& operator-=(difference_type n) noexcept { return *this += -n; }

  METL_NODISCARD friend ring_iterator operator+(ring_iterator it, difference_type n) noexcept {
    it += n;
    return it;
  }
  METL_NODISCARD friend ring_iterator operator+(difference_type n, ring_iterator it) noexcept {
    it += n;
    return it;
  }
  METL_NODISCARD friend ring_iterator operator-(ring_iterator it, difference_type n) noexcept {
    it -= n;
    return it;
  }
  METL_NODISCARD friend difference_type operator-(const ring_iterator& lhs,
                                                  const ring_iterator& rhs) noexcept {
    return static_cast<difference_type>(lhs.index_) - static_cast<difference_type>(rhs.index_);
  }

  METL_NODISCARD friend bool operator==(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return lhs.index_ == rhs.index_ && lhs.container_ == rhs.container_;
  }
  METL_NODISCARD friend bool operator!=(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return !(lhs == rhs);
  }
  METL_NODISCARD friend bool operator<(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return lhs.index_ < rhs.index_;
  }
  METL_NODISCARD friend bool operator>(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return rhs < lhs;
  }
  METL_NODISCARD friend bool operator<=(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return !(rhs < lhs);
  }
  METL_NODISCARD friend bool operator>=(const ring_iterator& lhs, const ring_iterator& rhs) noexcept {
    return !(lhs < rhs);
  }

  /// Exposed for the converting constructor above; not part of the contract.
  METL_NODISCARD constexpr Container* container() const noexcept { return container_; }
  METL_NODISCARD constexpr std::size_t index() const noexcept { return index_; }

 private:
  Container* container_;
  std::size_t index_;
};

/// The elements, head and size of a `ring_core`: its own class so that the
/// container's destructor can be trivial (detail/destroy_layer.hpp).
template <typename T, std::size_t Capacity>
class ring_state : capacity_storage<array_storage<T, Capacity>> {
  using storage_holder = capacity_storage<array_storage<T, Capacity>>;
  using size_type = std::size_t;

 public:
  constexpr ring_state() noexcept {
    if (in_constant_evaluation()) {
      this->zero_storage_for_constant_init();
    }
  }
  ~ring_state() = default;
  ring_state(const ring_state&) = delete;
  ring_state& operator=(const ring_state&) = delete;
  ring_state(ring_state&&) = delete;
  ring_state& operator=(ring_state&&) = delete;

  void pop_front() noexcept {
    // Hard, not METL_ASSERT: unchecked, an empty pop would destroy a dead slot
    // and wrap size_ to SIZE_MAX, and the destructor would then loop ~2^64
    // times (fixed_vector's pop_back has the same guard).
    METL_HARDEN(size_ > 0);
    METL_DETAIL_REMOVES(*this)
    METL_DETAIL_RUNS(code, *this, removed)
    // Unlink first, then destroy: a destructor that calls back into the ring
    // must see the element gone, not destroy it a second time.
    T& leaving = storage_at(head_);
    head_ = advance(head_);
    --size_;
    leaving.~T();
  }

  void clear() noexcept {
    while (size_ != 0) {
      pop_front();
    }
  }

  using storage_holder::storage;

  // The index helpers never use `%`: ARMv6-M has no divide instruction, so
  // `% Capacity` for a capacity that is not a power of two is a call to
  // __aeabi_uidivmod on every access (#644). `advance` and `physical_index`
  // mask when Capacity is a power of two and compare otherwise; `retreat`
  // always compares. `if constexpr`, not `?:`: a zero-capacity ring must not even
  // instantiate the arithmetic, or MSVC warns of a possible division by zero
  // (C4724).
  static constexpr bool power_of_two_capacity = Capacity != 0 && (Capacity & (Capacity - 1)) == 0;

  // `index` is below Capacity, so `index + 1` is at most Capacity.
  constexpr size_type advance(size_type index) const noexcept {
    if constexpr (Capacity == 0) {
      (void)index;
      return 0;
    } else if constexpr (power_of_two_capacity) {
      return (index + 1) & (Capacity - 1);
    } else {
      return index + 1 == Capacity ? 0 : index + 1;
    }
  }

  // Through the slot's byte address, not `data() + index`: GCC 14 for Cortex-M
  // makes the range-for up to 28 B larger with the latter.
  T& storage_at(size_type index) noexcept {
    if constexpr (Capacity == 0) {
      METL_DETAIL_NO_SLOT_IS_REACHED();
    }
    return *std::launder(static_cast<T*>(this->storage().slot(index)));
  }
  const T& storage_at(size_type index) const noexcept {
    if constexpr (Capacity == 0) {
      METL_DETAIL_NO_SLOT_IS_REACHED();
    }
    return *std::launder(static_cast<const T*>(this->storage().slot(index)));
  }

 protected:
  size_type head_ = 0;
  size_type size_ = 0;

 public:
  METL_DETAIL_IN_USE_MEMBER
};

/// Circular fixed-capacity storage shared by `ring_buffer` and `fixed_deque`.
///
/// Stores up to `Capacity` elements inline; performs NO heap allocation. Not
/// thread-safe. Element order is logical: index 0 is the front (oldest / head).
///
/// @tparam T Element type.
/// @tparam Capacity Maximum number of elements (fixed at compile time).
template <typename T, std::size_t Capacity>
// The copy and move operations are the gated ones below, which clang-tidy does not
// recognize as such (detail/copy_move_gate.hpp).
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class ring_core : destroy_layer<ring_state<T, Capacity>, std::is_trivially_destructible_v<T>> {
  static_assert(std::is_object_v<T> && !std::is_array_v<T>, METL_DETAIL_OBJECT_TYPE_MESSAGE);

  using state_base = ring_state<T, Capacity>;
  using state_base::advance;
  using state_base::head_;
  using state_base::power_of_two_capacity;
  using state_base::size_;
  using state_base::storage_at;

 public:
  using value_type = T;
  using size_type = std::size_t;
  using reference = T&;
  using const_reference = const T&;

  /// Constructs an empty core.
  // Constant-initialized at namespace scope since C++20 (see
  // detail/constant_init.hpp); a local one stores nothing to the buffer.
  // Not `= default`: value-initialization would then zero the whole buffer.
  // NOLINTNEXTLINE(modernize-use-equals-default,hicpp-use-equals-default)
  constexpr ring_core() noexcept {}

  ~ring_core() = default;

  /// Copy-constructs by copying each element of `other` in order.
  // Element-inserting constructors delegate to the empty constructor first.
  // Once it returns the object is fully constructed, so if copying or moving
  // an element throws part-way, the destructor runs and destroys exactly the
  // elements already inserted; nothing leaks.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  ring_core(detail::gated_param<std::is_copy_constructible_v<T>, const ring_core&, 0> other) : ring_core() {
    METL_DETAIL_READS(seen, other)
    for (size_type i = 0; i < other.size_; ++i) {
      (void)emplace_back(other.at(i));
      METL_DETAIL_READ(seen, other)
    }
  }

  /// Move-constructs by moving each element out of `other`, leaving it valid but
  /// unspecified.
  // The gated copy or move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  ring_core(detail::gated_param<std::is_move_constructible_v<T>, ring_core&&, 1> other) noexcept(
      std::is_nothrow_move_constructible_v<T>)
      : ring_core() {
    {
      METL_DETAIL_RUNS(code, other, any)
      for (size_type i = 0; i < other.size_; ++i) {
        (void)emplace_back(static_cast<T&&>(other.at(i)));
      }
    }
    other.clear();
  }

  ring_core& operator=(detail::gated_param<std::is_copy_constructible_v<T>, const ring_core&, 2> other) {
    if (this == &other) {
      return *this;
    }

    clear();
    METL_DETAIL_READS(seen, other)
    for (size_type i = 0; i < other.size_; ++i) {
      (void)emplace_back(other.at(i));
      METL_DETAIL_READ(seen, other)
    }
    return *this;
  }

  ring_core& operator=(detail::gated_param<std::is_move_constructible_v<T>, ring_core&&, 3> other) noexcept(
      std::is_nothrow_move_constructible_v<T>) {
    if (this == &other) {
      return *this;
    }

    clear();
    {
      METL_DETAIL_RUNS(code, other, any)
      for (size_type i = 0; i < other.size_; ++i) {
        (void)emplace_back(static_cast<T&&>(other.at(i)));
      }
    }
    other.clear();
    return *this;
  }

  /// Returns the fixed capacity (`Capacity`).
  METL_NODISCARD constexpr size_type capacity() const noexcept { return Capacity; }

  /// Returns a reference to the front (oldest) element.
  /// @pre Non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference front() noexcept {
    METL_ASSERT(size_ > 0);
    return storage_at(head_);
  }

  /// Returns a reference to the front (oldest) element.
  /// @pre Non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference front() const noexcept {
    METL_ASSERT(size_ > 0);
    return storage_at(head_);
  }

  /// Returns a reference to the back (newest) element.
  /// @pre Non-empty; asserts and aborts otherwise.
  METL_NODISCARD reference back() noexcept {
    METL_ASSERT(size_ > 0);
    return storage_at(physical_index(size_ - 1));
  }

  /// Returns a reference to the back (newest) element.
  /// @pre Non-empty; asserts and aborts otherwise.
  METL_NODISCARD const_reference back() const noexcept {
    METL_ASSERT(size_ > 0);
    return storage_at(physical_index(size_ - 1));
  }

  /// Accesses the element at logical `index` (0 == front).
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD reference at(size_type index) noexcept {
    METL_ASSERT(index < size_);
    return storage_at(physical_index(index));
  }

  /// Accesses the element at logical `index` (0 == front).
  /// @pre `index < size()`; out-of-range asserts and aborts (does not throw).
  METL_NODISCARD const_reference at(size_type index) const noexcept {
    METL_ASSERT(index < size_);
    return storage_at(physical_index(index));
  }

  /// Accesses the element at logical `index`. @pre `index < size()`; asserts otherwise.
  METL_NODISCARD reference operator[](size_type index) noexcept { return at(index); }
  /// Accesses the element at logical `index`. @pre `index < size()`; asserts otherwise.
  METL_NODISCARD const_reference operator[](size_type index) const noexcept { return at(index); }

  /// Returns true if the container holds no elements.
  METL_NODISCARD constexpr bool empty() const noexcept { return size_ == 0; }
  /// Returns true if the container has reached its fixed capacity.
  METL_NODISCARD constexpr bool full() const noexcept { return size_ == Capacity; }
  /// Returns the number of elements currently stored.
  METL_NODISCARD constexpr size_type size() const noexcept { return size_; }

  // --- iteration -------------------------------------------------------------
  // In LOGICAL order: begin() is the front (oldest), as for front()/pop_front().
  using iterator = ring_iterator<ring_core, reference, T*>;
  using const_iterator = ring_iterator<const ring_core, const_reference, const T*>;
  using reverse_iterator = std::reverse_iterator<iterator>;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;

  METL_NODISCARD iterator begin() noexcept { return iterator(this, 0); }
  METL_NODISCARD iterator end() noexcept { return iterator(this, size_); }
  METL_NODISCARD const_iterator begin() const noexcept { return const_iterator(this, 0); }
  METL_NODISCARD const_iterator end() const noexcept { return const_iterator(this, size_); }
  METL_NODISCARD const_iterator cbegin() const noexcept { return begin(); }
  METL_NODISCARD const_iterator cend() const noexcept { return end(); }

  METL_NODISCARD reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  METL_NODISCARD reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  METL_NODISCARD const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  METL_NODISCARD const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
  METL_NODISCARD const_reverse_iterator crbegin() const noexcept { return rbegin(); }
  METL_NODISCARD const_reverse_iterator crend() const noexcept { return rend(); }

  /// Returns the current elements as two contiguous spans, oldest first: every
  /// element of `first`, then every element of `second`. `second` is empty
  /// unless the elements wrap past the end of the storage, so code that must
  /// see every element has to use both.
  /// @note The spans cover the elements held at the call and do not follow later
  ///       changes. Do not use the part that covered a removed element: its slot
  ///       may hold a newer one. `push_overwrite` on a full `ring_buffer` removes one.
  METL_NODISCARD std::pair<span<T>, span<T>> as_spans() noexcept {
    const size_type run = first_run();
    T* const slots = this->storage().data();
    return {span<T>(slots + head_, run), span<T>(slots, size_ - run)};
  }
  /// Returns the current elements as two contiguous read-only spans, oldest first.
  METL_NODISCARD std::pair<span<const T>, span<const T>> as_spans() const noexcept {
    const size_type run = first_run();
    const T* const slots = this->storage().data();
    return {span<const T>(slots + head_, run), span<const T>(slots, size_ - run)};
  }

  /// Constructs an element in place at the back if there is room.
  /// @return true on success; false if full (no assert).
  /// @note `T`'s constructor must not use this container (docs/CHOOSING.md, "What
  ///       an element may do while a container works on it").
  template <typename... Args>
  METL_NODISCARD bool try_emplace_back(Args&&... args) {
    if (size_ == Capacity) {
      return false;
    }
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    // Claim the slot before T's constructor runs, so a constructor that pushes
    // into this ring gets the next one; undone if the constructor throws. A
    // constructor that pushed and then threw left a live element past the
    // unconstructed slot, which cannot be undone without moving it (#638).
    const size_type claimed = ++size_;
    const size_type slot = physical_index(claimed - 1);
    auto undo = make_scope_exit([this, claimed]() noexcept {
      METL_HARDEN(size_ == claimed);
      --size_;
    });
    ::new (slot_address(slot)) T(std::forward<Args>(args)...);
    undo.release();
    return true;
  }

  /// Constructs an element in place at the back and returns a reference to it.
  /// @pre Not full; overflow asserts and aborts.
  template <typename... Args>
  reference emplace_back(Args&&... args) {
    // Where the element will be built, taken before T's constructor runs: if
    // that constructor pushes into this ring, back() is the inner element.
    const size_type slot = physical_index(size_);
    const bool inserted = try_emplace_back(std::forward<Args>(args)...);
    METL_ASSERT(inserted);
    if (!inserted) {
      // With METL_ASSERT stripped, a full ring returns its newest element -- an
      // object, unless Capacity is 0 and there is none to return.
      METL_HARDEN(size_ > 0);
      return back();
    }
    // Through the address it was built at, so the compiler sees one object: the
    // form storage_at uses made clang read a stored element back.
    return *std::launder(static_cast<T*>(slot_address(slot)));
  }

  /// Appends a copy of `value` at the back if there is room; false when full.
  METL_NODISCARD bool try_push_back(const T& value) { return try_emplace_back(value); }
  /// Appends `value` by move at the back if there is room; false when full.
  METL_NODISCARD bool try_push_back(T&& value) { return try_emplace_back(static_cast<T&&>(value)); }

  /// Appends a copy of `value` at the back. @pre Not full; overflow asserts.
  reference push_back(const T& value) { return emplace_back(value); }
  /// Appends `value` by move at the back. @pre Not full; overflow asserts.
  reference push_back(T&& value) { return emplace_back(std::move(value)); }

  /// Removes the front (oldest) element.
  /// @note The element leaves the container before its destructor runs, which may
  ///       remove others but not insert (docs/CHOOSING.md, "What an element may do
  ///       while a container works on it").
  /// @pre Non-empty; asserts and aborts otherwise.
  void pop_front() noexcept { state_base::pop_front(); }

  /// Removes all elements.
  void clear() noexcept { state_base::clear(); }

 protected:
  // Front insertion and back removal, which fixed_deque makes public. They live
  // here so that one class keeps head_ and size_ consistent.
  template <typename... Args>
  METL_NODISCARD bool try_emplace_front(Args&&... args) {
    if (size_ == Capacity) {
      return false;
    }
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_RUNS(code, *this, any)
    // Claim the slot before T's constructor runs, so a constructor that pushes
    // into this ring gets another one. If the constructor throws the claim is
    // undone, so head_ never stays on an unconstructed slot.
    // A constructor that pushed and then threw left a live element beside the
    // unconstructed slot, which cannot be undone without moving it (#638).
    const size_type previous_head = head_;
    const size_type slot = retreat(head_);
    head_ = slot;
    const size_type claimed = ++size_;
    auto undo = make_scope_exit([this, previous_head, slot, claimed]() noexcept {
      METL_HARDEN(head_ == slot && size_ == claimed);
      head_ = previous_head;
      --size_;
    });
    ::new (slot_address(slot)) T(std::forward<Args>(args)...);
    undo.release();
    return true;
  }

  template <typename... Args>
  reference emplace_front(Args&&... args) {
    // Where the element will be built, taken before T's constructor runs: if
    // that constructor pushes to the front, front() is the inner element.
    const size_type slot = retreat(head_);
    const bool inserted = try_emplace_front(std::forward<Args>(args)...);
    METL_ASSERT(inserted);
    if (!inserted) {
      // With METL_ASSERT stripped, a full ring returns its front element -- an
      // object, unless Capacity is 0 and there is none to return.
      METL_HARDEN(size_ > 0);
      return front();
    }
    // Through the address it was built at, as in emplace_back.
    return *std::launder(static_cast<T*>(slot_address(slot)));
  }

  void pop_back() noexcept {
    // Hard, for the reason pop_front gives.
    METL_HARDEN(size_ > 0);
    METL_DETAIL_REMOVES(*this)
    METL_DETAIL_RUNS(code, *this, removed)
    --size_;  // shrink first, then destroy, as in pop_front
    storage_at(physical_index(size_)).~T();
  }

  static constexpr bool swap_cannot_throw =
      std::is_nothrow_move_constructible_v<T> && std::is_nothrow_swappable_v<T>;

  // Swaps the elements at each logical position both rings hold, then moves
  // the longer ring's tail across. Each ring keeps its own head, so an
  // iterator keeps its logical position.
  void swap_core(ring_core& other) noexcept(swap_cannot_throw) {
    if (this == &other) {
      return;
    }
    using std::swap;
    // Both sizes are read again each time: the temporary a swap may use has a
    // destructor, and that may remove elements.
    METL_DETAIL_INSERTS(*this)
    METL_DETAIL_INSERTS(other) {
      METL_DETAIL_RUNS(code, *this, any)
      METL_DETAIL_RUNS(other_code, other, any)
      for (size_type i = 0; i < size_ && i < other.size_; ++i) {
        swap(at(i), other.at(i));
      }
    }
    if (size_ != other.size_) {
      ring_core& shorter = (size_ < other.size_) ? *this : other;
      ring_core& longer = (size_ < other.size_) ? other : *this;
      const size_type common = shorter.size_;
      // emplace_back counts each element into `shorter` as soon as it exists,
      // so a throwing move leaves each ring owning exactly what it holds.
      METL_DETAIL_RUNS(longer_code, longer, any)
      for (size_type i = common; i < longer.size_; ++i) {
        (void)shorter.emplace_back(static_cast<T&&>(longer.at(i)));
      }
      METL_DETAIL_RUNS(shorter_code, shorter, any)
      while (longer.size_ > common) {
        --longer.size_;  // shrink first, then destroy, as in pop_front
        longer.storage_at(longer.physical_index(longer.size_)).~T();
      }
    }
  }

 private:
  constexpr size_type retreat(size_type index) const noexcept {
    if constexpr (Capacity == 0) {
      (void)index;
      return 0;
    } else {
      return index == 0 ? Capacity - 1 : index - 1;
    }
  }

  // `head_` is below Capacity and `logical_index` at most Capacity, so the sum
  // is below 2 * Capacity and one subtraction wraps it.
  constexpr size_type physical_index(size_type logical_index) const noexcept {
    if constexpr (Capacity == 0) {
      (void)logical_index;
      return 0;
    } else if constexpr (power_of_two_capacity) {
      return (head_ + logical_index) & (Capacity - 1);
    } else {
      const size_type sum = head_ + logical_index;
      return sum >= Capacity ? sum - Capacity : sum;
    }
  }

  // How many elements sit in one piece from `head_`; the rest start at slot 0.
  constexpr size_type first_run() const noexcept {
    const size_type room = Capacity - head_;
    return size_ < room ? size_ : room;
  }

  // The raw slot, for placement new.
  // A zero-capacity ring stores no element, so no slot is ever reached
  // (METL_DETAIL_NO_SLOT_IS_REACHED says why it is said).
  void* slot_address(size_type index) noexcept {
    if constexpr (Capacity == 0) {
      METL_DETAIL_NO_SLOT_IS_REACHED();
    }
    // `data() + index`, not `slot(index)`: clang then folds the index into the
    // store. With the byte address, push_overwrite took one more instruction.
    return this->storage().data() + index;
  }

 public:
  METL_DETAIL_IN_USE_FROM(state_base)
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
