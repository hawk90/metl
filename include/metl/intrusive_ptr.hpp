#pragma once

/// @file
/// @brief Progress guarantees for `metl::intrusive_ptr` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | move construction, `detach`, `swap` (either counter kind) | wait-free, bounded |
///   | copy, assignment, `reset` (`refcount_kind::non_atomic`) | wait-free, bounded |
///   | copy, assignment, `reset` (`refcount_kind::atomic`) | **lock-free**, not wait-free |
///   | releasing the last reference | **plus the pointee's destructor** |
///
/// Move construction, `detach` and `swap` only move the pointer and never touch
/// the count, so they are wait-free whichever counter is in use.
///
/// The default non-atomic counter is a plain increment or decrement, so it is
/// wait-free. The atomic counter is a `fetch_add`/`fetch_sub`, which on ARMv7-M and
/// other load-linked/store-conditional machines is an `LDREX`/`STREX` retry loop
/// with no bound on the retry count -- lock-free, and therefore multi-core only
/// under docs/SCOPE.md section 1. ARMv6-M has no such instruction at all, and the
/// `static_assert` in `intrusive_ref_counter` refuses that combination rather than
/// letting the toolchain fall back to a libatomic call.
///
/// Dropping the last reference runs the pointee's destructor inline, so that cost
/// belongs to whoever released it -- which on a deadline is worth knowing before
/// the release happens on the deadline's thread.

#include "metl/compiler.hpp"
#include "metl/config.hpp"

#include <atomic>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief Tag type selecting the adopt-reference intrusive_ptr constructor.
struct adopt_ref_t {
  explicit constexpr adopt_ref_t(int) noexcept {}
};

/// @brief Tag type selecting the retain-reference intrusive_ptr constructor.
struct retain_ref_t {
  explicit constexpr retain_ref_t(int) noexcept {}
};

/// @brief Tag: take ownership of a strong reference already counted (no add-ref).
inline constexpr adopt_ref_t adopt_ref{0};
/// @brief Tag: acquire a new strong reference (add-ref on construction).
inline constexpr retain_ref_t retain_ref{0};

/// @brief Selects a non-atomic or atomic reference counter.
///
/// `atomic` makes the count safe when different `intrusive_ptr` objects that
/// share a pointee are copied or released in different threads. One
/// `intrusive_ptr` object used by several threads, and the pointee's own data,
/// still need a lock.
enum class refcount_kind { non_atomic, atomic };

/// @brief CRTP base adding an embedded reference count and intrusive_ptr hooks.
///
/// Derive as `class T : public intrusive_ref_counter<T>` to make T usable with
/// intrusive_ptr. The friend hooks intrusive_ptr_add_ref / intrusive_ptr_release
/// maintain the count. A new object's count is 0: make its first pointer with
/// `retain_ref`. When the count returns to zero, `~T()` runs in place and nothing
/// else happens: the storage is not released, and nothing is told that the
/// object is gone. No heap allocation is performed.
///
/// So the object must live in storage that will not destroy it again: a static
/// or stack buffer the caller placement-news into, or a raw block from
/// `arena_allocator::try_allocate` or `monotonic_buffer`. **Not** an object from
/// `object_pool`, `handle_pool` or `arena_allocator::try_emplace`/`emplace`:
/// those still count the object as live after the last release, and destroy it
/// a second time when the slot is freed or the arena rewinds (#573). To return
/// a slot at zero, do not use this base: give the type its own
/// `intrusive_ptr_add_ref` and `intrusive_ptr_release`, and have the release
/// call the pool's `destroy`.
/// @tparam Derived The most-derived type (CRTP self-type).
/// @tparam Kind Non-atomic (default) or atomic counting; see `refcount_kind`.
/// @warning On release, the object is destroyed through `Derived`; a
///          static_assert requires Derived to be `final` or to have a virtual
///          destructor so the correct most-derived object is destroyed.
template <typename Derived, refcount_kind Kind = refcount_kind::non_atomic>
class intrusive_ref_counter {
  // An atomic counter needs a lock-free read-modify-write on std::size_t.
  // ARMv7-M and up have LDREX/STREX and the compiler inlines it; **ARMv6-M
  // (Cortex-M0/M0+) has neither**, so GCC emits calls to __atomic_fetch_add_4 /
  // __atomic_fetch_sub_4 and a bare-metal toolchain ships no libatomic to
  // resolve them.
  //
  // Without this assert the failure is `undefined reference to
  // __atomic_fetch_add_4` at link time, pointing at a mangled symbol inside
  // intrusive_ptr::reset — which tells a user nothing about what to do.
  //
  // On a single-core MCU the answer is usually refcount_kind::non_atomic plus a
  // metl::guarded<..., metl::irq_lock> around any ISR-shared access: masking
  // interrupts is what makes that safe there, not an atomic counter.
  static_assert(Kind == refcount_kind::non_atomic || std::atomic<std::size_t>::is_always_lock_free,
                "metl::intrusive_ref_counter<Derived, refcount_kind::atomic> requires a lock-free "
                "atomic read-modify-write on std::size_t, which ARMv6-M (Cortex-M0/M0+) does not "
                "have. Use refcount_kind::non_atomic there, guarding ISR-shared access with "
                "metl::guarded<T, metl::irq_lock>.");

 public:
  static constexpr refcount_kind kind = Kind;

  /// @brief Returns the current strong reference count.
  METL_NODISCARD std::size_t use_count() const noexcept {
    if constexpr (Kind == refcount_kind::atomic) {
      return refcount_.load(std::memory_order_acquire);
    } else {
      return refcount_;
    }
  }

 protected:
  constexpr intrusive_ref_counter() noexcept : refcount_(0) {}
  intrusive_ref_counter(const intrusive_ref_counter&) noexcept : refcount_(0) {}
  intrusive_ref_counter& operator=(const intrusive_ref_counter&) noexcept {
    // Reference count is intrinsic to the object identity, not its value.
    // Preserve current refcount on assignment.
    return *this;
  }
  ~intrusive_ref_counter() = default;

 private:
  using counter_t = std::conditional_t<Kind == refcount_kind::atomic, std::atomic<std::size_t>, std::size_t>;
  mutable counter_t refcount_;

  friend void intrusive_ptr_add_ref(const Derived* ptr) noexcept {
    METL_ASSERT(ptr != nullptr);
    const auto* base = static_cast<const intrusive_ref_counter*>(ptr);
    if constexpr (Kind == refcount_kind::atomic) {
      base->refcount_.fetch_add(1, std::memory_order_relaxed);
    } else {
      ++base->refcount_;
    }
  }

  friend void intrusive_ptr_release(const Derived* ptr) noexcept {
    METL_ASSERT(ptr != nullptr);
    const auto* base = static_cast<const intrusive_ref_counter*>(ptr);
    std::size_t prev;
    if constexpr (Kind == refcount_kind::atomic) {
      prev = base->refcount_.fetch_sub(1, std::memory_order_acq_rel);
    } else {
      prev = base->refcount_--;
    }
    METL_HARDEN(prev != 0);
    if (prev == 1) {
      // Destroy the object in place. The storage stays the caller's; see the
      // class comment for which storage is safe.
      //
      // Contract: destruction goes through Derived, so Derived must be the
      // most-derived type. A non-final Derived with a non-virtual destructor
      // that is further subclassed would be sliced here (UB / leaked members).
      // Enforce the safe cases: Derived is a concrete leaf (final) or a
      // polymorphic base with a virtual destructor (virtual dispatch destroys
      // the real most-derived object correctly).
      static_assert(std::is_final_v<Derived> || std::has_virtual_destructor_v<Derived>,
                    "intrusive_ref_counter<Derived>: the reference-count release destroys the "
                    "object through Derived. To keep that well-defined, declare Derived 'final' "
                    "(concrete leaf types) or give it a virtual destructor (bases meant to be "
                    "subclassed).");
      static_cast<const Derived*>(ptr)->~Derived();
    }
  }
};

// METL_INTRUSIVE_PTR_TRIVIAL_ABI — an ABI switch, off by default.
//
// On, intrusive_ptr is [[clang::trivial_abi]]: Clang passes and returns it in a
// register and the CALLEE destroys a by-value parameter. GCC ignores the
// attribute and passes it in memory, so a function taking or returning
// intrusive_ptr by value has two incompatible ABIs, and a program mixing GCC-
// and Clang-built objects crashes there (a vendor library built with one, the
// application with the other). It also moves when a by-value parameter is
// destroyed. libc++ keeps the same optimisation for unique_ptr opt-in for the
// same reason.
//
// Turn it on only when every object that passes an intrusive_ptr is built by
// Clang, and uniformly: like METL_HARDENING it must match across a program.
//
// The default is in <metl/detail/abi.hpp>, and the ABI tag records whether the
// attribute is in effect.
#if METL_DETAIL_INTRUSIVE_PTR_TRIVIAL_ABI_EFFECTIVE
#define METL_DETAIL_INTRUSIVE_PTR_ABI METL_ATTRIBUTE_TRIVIAL_ABI
#else
#define METL_DETAIL_INTRUSIVE_PTR_ABI
#endif

/// @brief Owning smart pointer for types carrying their own reference count.
///
/// Manages the strong reference count through the ADL hooks
/// intrusive_ptr_add_ref / intrusive_ptr_release (supplied by
/// intrusive_ref_counter or user-defined). Copy shares ownership (add-ref); move
/// transfers it. No separate control block and no heap allocation of its own.
/// @tparam T Pointee type providing the intrusive ref-count hooks.
/// @warning The pointee must supply the intrusive_ptr_add_ref /
///          intrusive_ptr_release hooks, or use will fail to compile.
template <typename T>
class METL_DETAIL_INTRUSIVE_PTR_ABI intrusive_ptr {
 public:
  using element_type = T;
  using pointer = T*;

  /// @brief Constructs an empty (null) pointer.
  constexpr intrusive_ptr() noexcept : ptr_(nullptr) {}
  /// @brief Constructs an empty (null) pointer.
  constexpr intrusive_ptr(std::nullptr_t) noexcept : ptr_(nullptr) {}

  /// @brief Adopts an existing strong reference without incrementing the count.
  /// @param ptr Raw pointer whose reference is transferred to this object.
  /// @pre The caller owns a counted reference, such as one from `detach()`. A
  ///      newly constructed object has none: use `retain_ref`.
  intrusive_ptr(pointer ptr, adopt_ref_t) noexcept : ptr_(ptr) {}

  /// @brief Retains a new strong reference, incrementing the count.
  /// @param ptr Raw pointer to share ownership of (may be null).
  intrusive_ptr(pointer ptr, retain_ref_t) : ptr_(ptr) {
    if (ptr_ != nullptr) {
      intrusive_ptr_add_ref(ptr_);
    }
  }

  /// @brief Copy constructor; shares ownership by incrementing the count.
  intrusive_ptr(const intrusive_ptr& other) : ptr_(other.ptr_) {
    if (ptr_ != nullptr) {
      intrusive_ptr_add_ref(ptr_);
    }
  }

  /// @brief Move constructor; transfers ownership and nulls the source.
  intrusive_ptr(intrusive_ptr&& other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }

  /// @brief Converting copy constructor from `intrusive_ptr<U>` when `U*` converts to `T*`;
  ///        shares ownership by incrementing the count.
  template <typename U, typename = std::enable_if_t<std::is_convertible_v<U*, T*> && !std::is_same_v<U, T>>>
  intrusive_ptr(const intrusive_ptr<U>& other) : ptr_(other.get()) {
    if (ptr_ != nullptr) {
      intrusive_ptr_add_ref(ptr_);
    }
  }

  /// @brief Converting move constructor from `intrusive_ptr<U>`; transfers ownership
  ///        without touching the count and nulls the source.
  template <typename U, typename = std::enable_if_t<std::is_convertible_v<U*, T*> && !std::is_same_v<U, T>>>
  intrusive_ptr(intrusive_ptr<U>&& other) noexcept : ptr_(other.detach()) {}

  /// @brief Destructor; releases the held reference if any.
  ~intrusive_ptr() { reset(); }

  /// @brief Copy assignment; releases the current reference and shares `other`.
  intrusive_ptr& operator=(const intrusive_ptr& other) {
    if (this == &other) {
      return *this;
    }

    // Take the new reference before dropping the old one: the release can
    // destroy the object that owns `other` (`p = p->next` on a list).
    pointer incoming = other.ptr_;
    if (incoming != nullptr) {
      intrusive_ptr_add_ref(incoming);
    }
    release_and_store(incoming);
    return *this;
  }

  /// @brief Move assignment; releases the current reference and takes `other`.
  intrusive_ptr& operator=(intrusive_ptr&& other) noexcept {
    if (this == &other) {
      return *this;
    }

    // Read `other` before the release, for the same reason as copy assignment.
    pointer incoming = other.ptr_;
    other.ptr_ = nullptr;
    release_and_store(incoming);
    return *this;
  }

  /// @brief Releases the held reference, becoming empty.
  intrusive_ptr& operator=(std::nullptr_t) noexcept {
    reset();
    return *this;
  }

  /// @brief Returns the raw pointer without affecting the reference count.
  METL_NODISCARD pointer get() const noexcept { return ptr_; }

  /// @brief Dereferences the managed object.
  /// @pre The pointer must be non-null.
  METL_NODISCARD T& operator*() const noexcept {
    METL_ASSERT(ptr_ != nullptr);
    return *ptr_;
  }
  /// @brief Member access on the managed object.
  /// @pre The pointer must be non-null.
  METL_NODISCARD pointer operator->() const noexcept {
    METL_ASSERT(ptr_ != nullptr);
    return ptr_;
  }

  /// @brief Tests whether a non-null object is held.
  METL_NODISCARD constexpr explicit operator bool() const noexcept { return ptr_ != nullptr; }
  /// @brief Tests whether a non-null object is held.
  METL_NODISCARD constexpr bool has_value() const noexcept { return ptr_ != nullptr; }

  /// @brief Releases the held reference (decrementing the count) and nulls this.
  void reset() noexcept { release_and_store(nullptr); }

  /// @brief Releases ownership without decrementing the reference count.
  /// @return The raw pointer; the caller now owns the strong reference and must
  ///         eventually release it.
  METL_NODISCARD pointer detach() noexcept {
    pointer result = ptr_;
    ptr_ = nullptr;
    return result;
  }

  /// @brief Swaps the managed pointers of two intrusive_ptr objects.
  void swap(intrusive_ptr& other) noexcept {
    pointer temp = ptr_;
    ptr_ = other.ptr_;
    other.ptr_ = temp;
  }

 private:
  // Stores `incoming`, then releases the previous pointer. The order matters:
  // the release may run a destructor that reaches back into `*this` or into
  // the source of `incoming`, so `ptr_` must already hold its final value.
  void release_and_store(pointer incoming) noexcept {
    pointer old = ptr_;
    ptr_ = incoming;
    if (old != nullptr) {
      intrusive_ptr_release(old);
    }
  }

  pointer ptr_;
};

// ---------------------------------------------------------------------------
// Comparison operators
// ---------------------------------------------------------------------------

template <typename T, typename U>
METL_NODISCARD inline bool operator==(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {
  return lhs.get() == rhs.get();
}

template <typename T, typename U>
METL_NODISCARD inline bool operator!=(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {
  return lhs.get() != rhs.get();
}

template <typename T, typename U>
METL_NODISCARD inline bool operator<(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {
  return std::less<>{}(lhs.get(), rhs.get());
}

template <typename T, typename U>
METL_NODISCARD inline bool operator<=(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {
  return !(rhs < lhs);
}

template <typename T, typename U>
METL_NODISCARD inline bool operator>(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {
  return rhs < lhs;
}

template <typename T, typename U>
METL_NODISCARD inline bool operator>=(const intrusive_ptr<T>& lhs, const intrusive_ptr<U>& rhs) noexcept {
  return !(lhs < rhs);
}

// intrusive_ptr<T> vs T*
template <typename T>
METL_NODISCARD inline bool operator==(const intrusive_ptr<T>& lhs, T* rhs) noexcept {
  return lhs.get() == rhs;
}

template <typename T>
METL_NODISCARD inline bool operator==(T* lhs, const intrusive_ptr<T>& rhs) noexcept {
  return lhs == rhs.get();
}

template <typename T>
METL_NODISCARD inline bool operator!=(const intrusive_ptr<T>& lhs, T* rhs) noexcept {
  return lhs.get() != rhs;
}

template <typename T>
METL_NODISCARD inline bool operator!=(T* lhs, const intrusive_ptr<T>& rhs) noexcept {
  return lhs != rhs.get();
}

template <typename T>
METL_NODISCARD inline bool operator<(const intrusive_ptr<T>& lhs, T* rhs) noexcept {
  return std::less<>{}(lhs.get(), rhs);
}

template <typename T>
METL_NODISCARD inline bool operator<(T* lhs, const intrusive_ptr<T>& rhs) noexcept {
  return std::less<>{}(lhs, rhs.get());
}

template <typename T>
METL_NODISCARD inline bool operator<=(const intrusive_ptr<T>& lhs, T* rhs) noexcept {
  return !(rhs < lhs);
}

template <typename T>
METL_NODISCARD inline bool operator<=(T* lhs, const intrusive_ptr<T>& rhs) noexcept {
  return !(rhs < lhs);
}

template <typename T>
METL_NODISCARD inline bool operator>(const intrusive_ptr<T>& lhs, T* rhs) noexcept {
  return rhs < lhs;
}

template <typename T>
METL_NODISCARD inline bool operator>(T* lhs, const intrusive_ptr<T>& rhs) noexcept {
  return rhs < lhs;
}

template <typename T>
METL_NODISCARD inline bool operator>=(const intrusive_ptr<T>& lhs, T* rhs) noexcept {
  return !(lhs < rhs);
}

template <typename T>
METL_NODISCARD inline bool operator>=(T* lhs, const intrusive_ptr<T>& rhs) noexcept {
  return !(lhs < rhs);
}

// intrusive_ptr<T> vs nullptr_t
template <typename T>
METL_NODISCARD inline bool operator==(const intrusive_ptr<T>& lhs, std::nullptr_t) noexcept {
  return lhs.get() == nullptr;
}

template <typename T>
METL_NODISCARD inline bool operator==(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {
  return rhs.get() == nullptr;
}

template <typename T>
METL_NODISCARD inline bool operator!=(const intrusive_ptr<T>& lhs, std::nullptr_t) noexcept {
  return lhs.get() != nullptr;
}

template <typename T>
METL_NODISCARD inline bool operator!=(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {
  return rhs.get() != nullptr;
}

template <typename T>
METL_NODISCARD inline bool operator<(const intrusive_ptr<T>& lhs, std::nullptr_t) noexcept {
  return std::less<T*>{}(lhs.get(), nullptr);
}

template <typename T>
METL_NODISCARD inline bool operator<(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {
  return std::less<T*>{}(nullptr, rhs.get());
}

template <typename T>
METL_NODISCARD inline bool operator<=(const intrusive_ptr<T>& lhs, std::nullptr_t) noexcept {
  return !(nullptr < lhs);
}

template <typename T>
METL_NODISCARD inline bool operator<=(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {
  return !(rhs < nullptr);
}

template <typename T>
METL_NODISCARD inline bool operator>(const intrusive_ptr<T>& lhs, std::nullptr_t) noexcept {
  return nullptr < lhs;
}

template <typename T>
METL_NODISCARD inline bool operator>(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {
  return rhs < nullptr;
}

template <typename T>
METL_NODISCARD inline bool operator>=(const intrusive_ptr<T>& lhs, std::nullptr_t) noexcept {
  return !(lhs < nullptr);
}

template <typename T>
METL_NODISCARD inline bool operator>=(std::nullptr_t, const intrusive_ptr<T>& rhs) noexcept {
  return !(nullptr < rhs);
}

// ---------------------------------------------------------------------------
// swap
// ---------------------------------------------------------------------------

/// @brief ADL swap for two intrusive_ptr objects.
template <typename T>
inline void swap(intrusive_ptr<T>& lhs, intrusive_ptr<T>& rhs) noexcept {
  lhs.swap(rhs);
}

METL_DETAIL_ABI_END
}  // namespace metl

// ---------------------------------------------------------------------------
// std::hash specialization
// ---------------------------------------------------------------------------

namespace std {

template <typename T>
struct hash<::metl::intrusive_ptr<T>> {
  METL_NODISCARD std::size_t operator()(const ::metl::intrusive_ptr<T>& ptr) const noexcept {
    return std::hash<T*>{}(ptr.get());
  }
};

}  // namespace std
