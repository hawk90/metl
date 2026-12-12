#pragma once

/// @file
/// @brief Progress guarantees for `metl::fixed_function` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | construct, assign, `reset`, `swap` | wait-free, bounded by `Capacity` bytes **plus the target's copy,
///   move and destructor** | | `operator()` | one indirect call **plus the target's own cost** |
///
/// The callable lives in `Capacity` bytes of inline storage, so storing one moves
/// at most that many bytes. What does the moving is the target's own copy or move
/// constructor, and `reset` runs its destructor, so those costs are the target's,
/// as `operator()`'s is. There is no heap, so there is no allocation cliff.
///
/// Invoking costs one indirect call through the operation table; what the stored
/// callable then does is not something this header can bound.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/constant_init.hpp"
#include "metl/detail/invocable.hpp"

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

// fixed_function<Sig, Capacity>
//   - SBO-based type-erased callable, copyable+movable.
//   - Specialized for both `R(Args...)` and `R(Args...) noexcept` signatures.
//
// fixed_any_invocable<Sig, Capacity>
//   - Move-only counterpart that accepts non-copyable callables.
//   - Specialized for both `R(Args...)` and `R(Args...) noexcept`.
//
// Notes:
//   - No exceptions, no heap, no RTTI.
//   - target<T>() / target_type() are intentionally omitted because they
//     require RTTI to be useful in the general case.
//   - Storage is aligned to alignof(std::max_align_t). A callable with
//     stricter alignment, or whose move constructor can throw (so that the
//     wrappers' own moves are noexcept), is rejected: the converting
//     constructors and assignments do not take it, so the error reads "no
//     matching constructor", and assign() names the condition in a
//     static_assert.

namespace metl {
METL_DETAIL_ABI_BEGIN

template <typename>
class delegate;
template <typename>
class function_ref;

namespace detail {

// -------- common operations table & helpers ---------------------------------

template <bool IsNoexcept, typename R, typename... Args>
struct invoke_traits;

template <typename R, typename... Args>
struct invoke_traits<false, R, Args...> {
  using invoke_fn = R (*)(void*, Args&&...);
};

template <typename R, typename... Args>
struct invoke_traits<true, R, Args...> {
  using invoke_fn = R (*)(void*, Args&&...) noexcept;
};

// Operations table for copyable callables.
template <bool IsNoexcept, typename R, typename... Args>
struct copyable_ops {
  typename invoke_traits<IsNoexcept, R, Args...>::invoke_fn invoke;
  void (*copy)(void*, const void*);
  void (*move)(void*, void*) noexcept;
  void (*destroy)(void*) noexcept;
};

// Operations table for move-only callables (any_invocable).
template <bool IsNoexcept, typename R, typename... Args>
struct moveonly_ops {
  typename invoke_traits<IsNoexcept, R, Args...>::invoke_fn invoke;
  void (*move)(void*, void*) noexcept;
  void (*destroy)(void*) noexcept;
};

// The storage pointer points at the buffer's first byte, not at the F built
// there, so each access goes through std::launder ([basic.life]/8): an F with
// a const or reference member, such as most capturing lambdas, needs it.
template <typename F, typename R, typename... Args>
R invoke_object(void* storage, Args&&... args) {
  auto* function = std::launder(static_cast<F*>(storage));
  if constexpr (std::is_void_v<R>) {
    // A value-returning callable in a `void` signature: discard the result, as
    // std::function does (the constraint already accepts it).
    (void)(*function)(std::forward<Args>(args)...);
  } else {
    return (*function)(std::forward<Args>(args)...);
  }
}

template <typename F, typename R, typename... Args>
R invoke_object_nx(void* storage, Args&&... args) noexcept {
  static_assert(noexcept((*static_cast<F*>(storage))(std::forward<Args>(args)...)),
                "callable must be noexcept to satisfy noexcept signature");
  auto* function = std::launder(static_cast<F*>(storage));
  if constexpr (std::is_void_v<R>) {
    (void)(*function)(std::forward<Args>(args)...);
  } else {
    return (*function)(std::forward<Args>(args)...);
  }
}

template <typename F>
void copy_object(void* destination, const void* source) {
  ::new (destination) F(*std::launder(static_cast<const F*>(source)));
}

template <typename F>
void move_object(void* destination, void* source) noexcept {
  ::new (destination) F(static_cast<F&&>(*std::launder(static_cast<F*>(source))));
}

template <typename F>
void destroy_object(void* storage) noexcept {
  std::launder(static_cast<F*>(storage))->~F();
}

// What the storage and the noexcept moves need from a callable. assign
// static_asserts each condition with its own message; the converting
// constructors and assignments also require it, so traits and overload
// resolution see an unsupported callable instead of a hard error inside them.
// They spell it with std::conjunction, which stops at the first false
// condition: for the wrapper's own type the is_same check is false and nothing
// after it is instantiated. Asking whether the wrapper is storable while its
// own move constructor is being resolved is a cycle that GCC 9 and Clang 11
// reject, though `&&` would never evaluate it.
// The invocable check comes before the copy, move and storable checks for the
// same reason. A container with `explicit C(const Compare&)` and a
// fixed_function Compare makes `is_copy_constructible<C>` try this constructor
// with `F = C`; C is not callable, so the conjunction stops there instead of
// asking C's copy and move traits while they are being computed (#692).
template <typename F>
struct is_storable_callable
    : std::bool_constant<alignof(F) <= alignof(std::max_align_t) && std::is_nothrow_move_constructible_v<F>> {
};

// The size condition, kept out of is_storable_callable so that assign can
// static_assert it with its own message, as it does the others.
template <typename F, std::size_t Capacity>
struct fits_capacity : std::bool_constant<sizeof(F) <= Capacity> {};

// Per-callable ops tables, specialized on noexcept-ness because a function
// pointer of `R(...) noexcept` is not convertible to `R(...)` in initializer
// lists.
template <typename F, bool IsNoexcept, typename R, typename... Args>
struct copyable_ops_for_t;

template <typename F, typename R, typename... Args>
struct copyable_ops_for_t<F, true, R, Args...> {
  static constexpr copyable_ops<true, R, Args...> value = {
      &invoke_object_nx<F, R, Args...>,
      &copy_object<F>,
      &move_object<F>,
      &destroy_object<F>,
  };
};

template <typename F, typename R, typename... Args>
struct copyable_ops_for_t<F, false, R, Args...> {
  static constexpr copyable_ops<false, R, Args...> value = {
      &invoke_object<F, R, Args...>,
      &copy_object<F>,
      &move_object<F>,
      &destroy_object<F>,
  };
};

template <typename F, bool IsNoexcept, typename R, typename... Args>
struct moveonly_ops_for_t;

template <typename F, typename R, typename... Args>
struct moveonly_ops_for_t<F, true, R, Args...> {
  static constexpr moveonly_ops<true, R, Args...> value = {
      &invoke_object_nx<F, R, Args...>,
      &move_object<F>,
      &destroy_object<F>,
  };
};

template <typename F, typename R, typename... Args>
struct moveonly_ops_for_t<F, false, R, Args...> {
  static constexpr moveonly_ops<false, R, Args...> value = {
      &invoke_object<F, R, Args...>,
      &move_object<F>,
      &destroy_object<F>,
  };
};

// -------- empty wrapper sources --------------------------------------------

template <bool IsNoexcept, std::size_t Capacity, typename R, typename... Args>
class fixed_function_impl;
template <bool IsNoexcept, std::size_t Capacity, typename R, typename... Args>
class fixed_any_invocable_impl;

template <bool IsNoexcept, std::size_t Capacity, typename R, typename... Args>
std::true_type is_fixed_callable_test(const fixed_function_impl<IsNoexcept, Capacity, R, Args...>*);
template <bool IsNoexcept, std::size_t Capacity, typename R, typename... Args>
std::true_type is_fixed_callable_test(const fixed_any_invocable_impl<IsNoexcept, Capacity, R, Args...>*);
template <typename Signature>
std::true_type is_fixed_callable_test(const delegate<Signature>*);
template <typename Signature>
std::true_type is_fixed_callable_test(const function_ref<Signature>*);
std::false_type is_fixed_callable_test(const void*);

// True for every METL callable wrapper that can be empty, whatever the
// signature and capacity: fixed_function, fixed_any_invocable, delegate and
// function_ref. A conversion must keep their emptiness (#639): the copy is
// taken by value, so an empty source stays empty.
template <typename F>
inline constexpr bool is_fixed_callable_v =
    decltype(is_fixed_callable_test(static_cast<const F*>(nullptr)))::value;

// -------- fixed_function implementation core --------------------------------

template <bool IsNoexcept, std::size_t Capacity, typename R, typename... Args>
class fixed_function_impl {
 public:
  /// Whether a callable of type `F` fits the inline storage: its size is at
  /// most `Capacity` and its alignment at most `std::max_align_t`'s.
  template <typename F>
  static constexpr bool fits =
      sizeof(std::decay_t<F>) <= Capacity && alignof(std::decay_t<F>) <= alignof(std::max_align_t);

  using ops_type = copyable_ops<IsNoexcept, R, Args...>;

  constexpr fixed_function_impl() noexcept : ops_(nullptr) { zero_for_constant_init(storage_); }
  // Delegates, so the empty state built from nullptr is constant-initialized too (#578).
  constexpr fixed_function_impl(std::nullptr_t) noexcept : fixed_function_impl() {}

  fixed_function_impl(const fixed_function_impl& other) : ops_(nullptr) {
    if (other.has_value()) {
      other.ops_->copy(storage_ptr(), other.storage_ptr_const());
      ops_ = other.ops_;
    }
  }

  fixed_function_impl(fixed_function_impl&& other) noexcept : ops_(nullptr) {
    if (other.has_value()) {
      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.reset();
    }
  }

  ~fixed_function_impl() { reset(); }

  fixed_function_impl& operator=(std::nullptr_t) noexcept {
    reset();
    return *this;
  }

  fixed_function_impl& operator=(const fixed_function_impl& other) {
    if (this == &other) {
      return *this;
    }
    if (!other.has_value()) {
      reset();
      return *this;
    }
    reset();
    other.ops_->copy(storage_ptr(), other.storage_ptr_const());
    ops_ = other.ops_;
    return *this;
  }

  fixed_function_impl& operator=(fixed_function_impl&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    if (!other.has_value()) {
      reset();
      return *this;
    }
    reset();
    other.ops_->move(storage_ptr(), other.storage_ptr());
    ops_ = other.ops_;
    other.reset();
    return *this;
  }

  METL_NODISCARD constexpr explicit operator bool() const noexcept { return ops_ != nullptr; }
  METL_NODISCARD constexpr bool has_value() const noexcept { return ops_ != nullptr; }

  void reset() noexcept {
    if (ops_ == nullptr) {
      return;
    }
    // Empty first, then destroy: a target whose destructor calls back into this
    // wrapper must find it empty, not destroy the target a second time.
    const ops_type* const ops = ops_;
    ops_ = nullptr;
    ops->destroy(storage_ptr());
  }

  void swap(fixed_function_impl& other) noexcept {
    if (this == &other) {
      return;
    }
    if (has_value() && other.has_value()) {
      // Temporary in local storage; constrained to Capacity.
      alignas(std::max_align_t) unsigned char tmp[Capacity];
      ops_->move(static_cast<void*>(&tmp), storage_ptr());
      const ops_type* tmp_ops = ops_;
      ops_->destroy(storage_ptr());

      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.ops_->destroy(other.storage_ptr());

      tmp_ops->move(other.storage_ptr(), static_cast<void*>(&tmp));
      other.ops_ = tmp_ops;
      tmp_ops->destroy(static_cast<void*>(&tmp));
    } else if (has_value()) {
      ops_->move(other.storage_ptr(), storage_ptr());
      other.ops_ = ops_;
      ops_->destroy(storage_ptr());
      ops_ = nullptr;
    } else if (other.has_value()) {
      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.ops_->destroy(other.storage_ptr());
      other.ops_ = nullptr;
    }
  }

 protected:
  template <typename F>
  void assign_callable(F&& function) {
    using decayed_type = std::decay_t<F>;

    static_assert(std::is_invocable_r_v<R, decayed_type&, Args...>,
                  "callable signature does not match fixed_function");
    static_assert(std::is_copy_constructible_v<decayed_type>,
                  "fixed_function requires a copy-constructible callable");
    static_assert(!IsNoexcept || std::is_nothrow_invocable_r_v<R, decayed_type&, Args...>,
                  "noexcept fixed_function requires a noexcept-invocable callable");
    static_assert(alignof(decayed_type) <= alignof(std::max_align_t),
                  "callable alignment exceeds fixed_function storage alignment");
    static_assert(sizeof(decayed_type) <= Capacity,
                  "callable is larger than the fixed_function Capacity: raise Capacity, or capture less");

    if constexpr (std::is_pointer_v<decayed_type>) {
      // Every function pointer arrives here, of the exact signature or of one
      // that only CONVERTS to it (`int (*)(long)` into `R(int)`). A null one
      // would be stored as an engaged target that jumps to 0.
      METL_HARDEN(function != nullptr);
    }

    if constexpr (is_fixed_callable_v<decayed_type>) {
      // An empty METL wrapper (fixed_function or fixed_any_invocable of any
      // signature or capacity, delegate, function_ref) gives an empty one, as
      // std::function's converting constructor does for an empty
      // std::function. Wrapped, it would report a target and assert when
      // called.
      if (!function) {
        reset();
        return;
      }
    }

    // Build the new target before releasing the old one: `function` may live
    // inside the current target (a stage that replaces itself with a member
    // it carries), and reset() would destroy it before it was copied.
    decayed_type incoming(std::forward<F>(function));
    reset();
    ::new (storage_ptr()) decayed_type(static_cast<decayed_type&&>(incoming));
    ops_ = &copyable_ops_for_t<decayed_type, IsNoexcept, R, Args...>::value;
  }

  void* storage_ptr() noexcept { return static_cast<void*>(&storage_[0]); }
  const void* storage_ptr_const() const noexcept { return static_cast<const void*>(&storage_[0]); }
  void* storage_ptr() const noexcept {
    // Used for invoke(); the called function receives non-const access to the
    // type-erased payload (mirrors std::function, whose operator() is const but
    // may call a mutable target). `storage_` is `mutable`, so obtaining a
    // non-const pointer to it from a const fixed_function is well-defined — even
    // for a const fixed_function, storage_ is not a const subobject.
    return const_cast<void*>(static_cast<const void*>(&storage_[0]));
  }

  alignas(std::max_align_t) mutable unsigned char storage_[Capacity == 0 ? 1 : Capacity];  // the public class
                                                                                           // rejects 0
  const ops_type* ops_;
};

// -------- fixed_any_invocable implementation core ---------------------------

template <bool IsNoexcept, std::size_t Capacity, typename R, typename... Args>
class fixed_any_invocable_impl {
 public:
  /// Whether a callable of type `F` fits the inline storage: its size is at
  /// most `Capacity` and its alignment at most `std::max_align_t`'s.
  template <typename F>
  static constexpr bool fits =
      sizeof(std::decay_t<F>) <= Capacity && alignof(std::decay_t<F>) <= alignof(std::max_align_t);

  using ops_type = moveonly_ops<IsNoexcept, R, Args...>;

  constexpr fixed_any_invocable_impl() noexcept : ops_(nullptr) { zero_for_constant_init(storage_); }
  constexpr fixed_any_invocable_impl(std::nullptr_t) noexcept : fixed_any_invocable_impl() {}

  fixed_any_invocable_impl(const fixed_any_invocable_impl&) = delete;
  fixed_any_invocable_impl& operator=(const fixed_any_invocable_impl&) = delete;

  fixed_any_invocable_impl(fixed_any_invocable_impl&& other) noexcept : ops_(nullptr) {
    if (other.has_value()) {
      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.reset();
    }
  }

  ~fixed_any_invocable_impl() { reset(); }

  fixed_any_invocable_impl& operator=(std::nullptr_t) noexcept {
    reset();
    return *this;
  }

  fixed_any_invocable_impl& operator=(fixed_any_invocable_impl&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    if (!other.has_value()) {
      reset();
      return *this;
    }
    reset();
    other.ops_->move(storage_ptr(), other.storage_ptr());
    ops_ = other.ops_;
    other.reset();
    return *this;
  }

  METL_NODISCARD constexpr explicit operator bool() const noexcept { return ops_ != nullptr; }
  METL_NODISCARD constexpr bool has_value() const noexcept { return ops_ != nullptr; }

  void reset() noexcept {
    if (ops_ == nullptr) {
      return;
    }
    // Empty first, then destroy: a target whose destructor calls back into this
    // wrapper must find it empty, not destroy the target a second time.
    const ops_type* const ops = ops_;
    ops_ = nullptr;
    ops->destroy(storage_ptr());
  }

  void swap(fixed_any_invocable_impl& other) noexcept {
    if (this == &other) {
      return;
    }
    if (has_value() && other.has_value()) {
      alignas(std::max_align_t) unsigned char tmp[Capacity];
      ops_->move(static_cast<void*>(&tmp), storage_ptr());
      const ops_type* tmp_ops = ops_;
      ops_->destroy(storage_ptr());

      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.ops_->destroy(other.storage_ptr());

      tmp_ops->move(other.storage_ptr(), static_cast<void*>(&tmp));
      other.ops_ = tmp_ops;
      tmp_ops->destroy(static_cast<void*>(&tmp));
    } else if (has_value()) {
      ops_->move(other.storage_ptr(), storage_ptr());
      other.ops_ = ops_;
      ops_->destroy(storage_ptr());
      ops_ = nullptr;
    } else if (other.has_value()) {
      other.ops_->move(storage_ptr(), other.storage_ptr());
      ops_ = other.ops_;
      other.ops_->destroy(other.storage_ptr());
      other.ops_ = nullptr;
    }
  }

 protected:
  template <typename F>
  void assign_callable(F&& function) {
    using decayed_type = std::decay_t<F>;

    static_assert(std::is_invocable_r_v<R, decayed_type&, Args...>,
                  "callable signature does not match fixed_any_invocable");
    static_assert(std::is_move_constructible_v<decayed_type>,
                  "fixed_any_invocable requires a move-constructible callable");
    static_assert(!IsNoexcept || std::is_nothrow_invocable_r_v<R, decayed_type&, Args...>,
                  "noexcept fixed_any_invocable requires a noexcept-invocable callable");
    static_assert(alignof(decayed_type) <= alignof(std::max_align_t),
                  "callable alignment exceeds fixed_any_invocable storage alignment");
    static_assert(
        sizeof(decayed_type) <= Capacity,
        "callable is larger than the fixed_any_invocable Capacity: raise Capacity, or capture less");

    if constexpr (std::is_pointer_v<decayed_type>) {
      // Every function pointer arrives here, of the exact signature or of one
      // that only CONVERTS to it (`int (*)(long)` into `R(int)`). A null one
      // would be stored as an engaged target that jumps to 0.
      METL_HARDEN(function != nullptr);
    }

    if constexpr (is_fixed_callable_v<decayed_type>) {
      // An empty METL wrapper (fixed_function or fixed_any_invocable of any
      // signature or capacity, delegate, function_ref) gives an empty one, as
      // std::function's converting constructor does for an empty
      // std::function. Wrapped, it would report a target and assert when
      // called.
      if (!function) {
        reset();
        return;
      }
    }

    // Build the new target before releasing the old one: `function` may live
    // inside the current target (a stage that replaces itself with a member
    // it carries), and reset() would destroy it before it was copied.
    decayed_type incoming(std::forward<F>(function));
    reset();
    ::new (storage_ptr()) decayed_type(static_cast<decayed_type&&>(incoming));
    ops_ = &moveonly_ops_for_t<decayed_type, IsNoexcept, R, Args...>::value;
  }

  void* storage_ptr() noexcept { return static_cast<void*>(&storage_[0]); }
  // `storage_` is `mutable`, so the const overload (used by the const
  // operator()) yields legitimate non-const access without UB — see the
  // fixed_function_impl overload for the full rationale.
  void* storage_ptr() const noexcept { return const_cast<void*>(static_cast<const void*>(&storage_[0])); }

  alignas(std::max_align_t) mutable unsigned char storage_[Capacity == 0 ? 1 : Capacity];  // the public class
                                                                                           // rejects 0
  const ops_type* ops_;
};

}  // namespace detail

// ============================================================================
// fixed_function
// ============================================================================

/// @brief Owning, type-erased callable stored in a fixed inline buffer.
///
/// Like std::function but with no heap allocation: the callable is copied into
/// an inline buffer of `Capacity` bytes (aligned to std::max_align_t). Copyable
/// and movable. Specialized for both `R(Args...)` and `R(Args...) noexcept`.
/// @par Reference invalidation
/// The target lives inside the wrapper. Assigning a new target, `= nullptr`,
/// moving from the wrapper, `swap` and destruction end or move it, so nothing
/// may keep a reference into it across those.
///
/// @tparam Signature The call signature, e.g. `int(float)` or `void() noexcept`.
/// @tparam Capacity Inline storage size in bytes (default 32).
/// @warning A callable larger than `Capacity` fails to compile; `fits<F>`
///          answers the question at compile time. A callable aligned more
///          strictly than `std::max_align_t` is rejected too (see the next note).
/// @note Converting from an empty `fixed_function` or `fixed_any_invocable` of
///       another signature or capacity gives an empty one, as `std::function`
///       does; an engaged one is stored as a callable like any other.
/// @note The stored callable must be nothrow move constructible: moving,
///       move-assigning and swapping the wrapper are `noexcept` and relocate
///       it. Every lambda whose captures move without throwing qualifies. One
///       that is not, or that is over-aligned, is not taken by the converting
///       constructors and assignments ("no matching constructor"); `assign`
///       names the condition in a static_assert.
/// @note Copy assignment destroys the current callable before it copies the
///       other one in: if that copy throws, the wrapper is left empty, where
///       `std::function` keeps its old target. There is no second buffer to
///       build the copy in first.
template <typename Signature, std::size_t Capacity = 32>
class fixed_function;  // primary template, undefined.

// ---- non-noexcept signature -------------------------------------------------

/// @brief fixed_function specialization for a non-noexcept `R(Args...)` signature.
template <typename R, typename... Args, std::size_t Capacity>
class fixed_function<R(Args...), Capacity> : public detail::fixed_function_impl<false, Capacity, R, Args...> {
  static_assert(Capacity > 0, "fixed_function Capacity must be at least 1: a target needs storage");

  using base = detail::fixed_function_impl<false, Capacity, R, Args...>;

 public:
  using base::operator bool;
  using base::fits;
  using base::has_value;
  using base::reset;
  using base::swap;

  /// @brief Constructs an empty fixed_function.
  constexpr fixed_function() noexcept = default;
  /// @brief Constructs an empty fixed_function.
  constexpr fixed_function(std::nullptr_t) noexcept : base(nullptr) {}

  /// @brief Constructs from a function pointer.
  /// @pre `function` is non-null. It must fit `Capacity`, checked at compile time.
  fixed_function(R (*function)(Args...)) : base() { assign(function); }

  /// @brief Constructs from any compatible copy-constructible callable.
  /// The decayed callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_function>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_copy_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_function(F&& function) : base() {
    assign(std::forward<F>(function));
  }

  fixed_function(const fixed_function&) = default;
  fixed_function(fixed_function&&) noexcept = default;
  fixed_function& operator=(const fixed_function&) = default;
  fixed_function& operator=(fixed_function&&) noexcept = default;
  ~fixed_function() = default;

  fixed_function& operator=(std::nullptr_t) noexcept {
    this->reset();
    return *this;
  }

  fixed_function& operator=(R (*function)(Args...)) {
    assign(function);
    return *this;
  }

  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_function>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_copy_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_function& operator=(F&& function) {
    assign(std::forward<F>(function));
    return *this;
  }

  /// @brief Invokes the stored callable.
  /// @pre A target must be stored (has_value() is true); else asserts.
  R operator()(Args... args) const {
    METL_HARDEN(this->ops_ != nullptr);
    return this->ops_->invoke(this->storage_ptr(), std::forward<Args>(args)...);
  }

  /// @brief Stores any compatible callable.
  /// The callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F>
  void assign(F&& function) {
    // Every public way of storing a callable comes through here. The wrapper's
    // own move, move-assignment and swap are noexcept and relocate the callable
    // through a type-erased move; a callable whose move throws there would
    // terminate the program. The wrapper cannot make its
    // noexcept depend on what it holds, so the callable is refused instead.
    // Lambdas whose captures move without throwing -- nearly all -- are fine.
    static_assert(!std::is_member_pointer_v<std::decay_t<F>>,
                  "fixed_function / fixed_any_invocable cannot store a member pointer: they call "
                  "their target as f(args...). Wrap it in a lambda");
    static_assert(std::is_nothrow_move_constructible_v<std::decay_t<F>>,
                  "fixed_function requires a callable that is nothrow move constructible");
    static_assert(sizeof(std::decay_t<F>) <= Capacity,
                  "callable is larger than the fixed_function Capacity: raise Capacity, or capture less");
    static_assert(!std::conjunction_v<std::is_invocable<std::decay_t<F>&, Args...>,
                                      detail::invoke_binds_temporary<R, std::decay_t<F>&, Args...>>,
                  "fixed_function returns a reference, and the callable's result would bind it to a "
                  "temporary that dies inside the call: return a reference, or change the signature "
                  "to return by value");
    this->assign_callable(std::forward<F>(function));
  }

  /// @brief Stores a function pointer.
  void assign(R (*function)(Args...)) { this->assign_callable(function); }
};

// ---- noexcept signature -----------------------------------------------------

/// @brief fixed_function specialization for a `R(Args...) noexcept` signature.
/// @note Requires a noexcept-invocable callable (enforced by static_assert).
template <typename R, typename... Args, std::size_t Capacity>
class fixed_function<R(Args...) noexcept, Capacity>
    : public detail::fixed_function_impl<true, Capacity, R, Args...> {
  static_assert(Capacity > 0, "fixed_function Capacity must be at least 1: a target needs storage");

  using base = detail::fixed_function_impl<true, Capacity, R, Args...>;

 public:
  using base::operator bool;
  using base::fits;
  using base::has_value;
  using base::reset;
  using base::swap;

  /// @brief Constructs an empty fixed_function.
  constexpr fixed_function() noexcept = default;
  /// @brief Constructs an empty fixed_function.
  constexpr fixed_function(std::nullptr_t) noexcept : base(nullptr) {}

  /// @brief Constructs from a noexcept function pointer.
  /// @pre `function` is non-null. It must fit `Capacity`, checked at compile time.
  fixed_function(R (*function)(Args...) noexcept) : base() { assign(function); }

  /// @brief Constructs from any compatible noexcept-invocable callable.
  /// The decayed callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_function>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_nothrow_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_copy_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_function(F&& function) : base() {
    assign(std::forward<F>(function));
  }

  fixed_function(const fixed_function&) = default;
  fixed_function(fixed_function&&) noexcept = default;
  fixed_function& operator=(const fixed_function&) = default;
  fixed_function& operator=(fixed_function&&) noexcept = default;
  ~fixed_function() = default;

  fixed_function& operator=(std::nullptr_t) noexcept {
    this->reset();
    return *this;
  }

  fixed_function& operator=(R (*function)(Args...) noexcept) {
    assign(function);
    return *this;
  }

  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_function>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_nothrow_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_copy_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_function& operator=(F&& function) {
    assign(std::forward<F>(function));
    return *this;
  }

  /// @brief Invokes the stored callable.
  /// @pre A target must be stored (has_value() is true); else asserts.
  R operator()(Args... args) const noexcept {
    METL_HARDEN(this->ops_ != nullptr);
    return this->ops_->invoke(this->storage_ptr(), std::forward<Args>(args)...);
  }

  /// @brief Stores any compatible callable.
  /// The callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F>
  void assign(F&& function) {
    // Every public way of storing a callable comes through here. The wrapper's
    // own move, move-assignment and swap are noexcept and relocate the callable
    // through a type-erased move; a callable whose move throws there would
    // terminate the program. The wrapper cannot make its
    // noexcept depend on what it holds, so the callable is refused instead.
    // Lambdas whose captures move without throwing -- nearly all -- are fine.
    static_assert(!std::is_member_pointer_v<std::decay_t<F>>,
                  "fixed_function / fixed_any_invocable cannot store a member pointer: they call "
                  "their target as f(args...). Wrap it in a lambda");
    static_assert(std::is_nothrow_move_constructible_v<std::decay_t<F>>,
                  "fixed_function requires a callable that is nothrow move constructible");
    static_assert(sizeof(std::decay_t<F>) <= Capacity,
                  "callable is larger than the fixed_function Capacity: raise Capacity, or capture less");
    static_assert(!std::conjunction_v<std::is_invocable<std::decay_t<F>&, Args...>,
                                      detail::invoke_binds_temporary<R, std::decay_t<F>&, Args...>>,
                  "fixed_function returns a reference, and the callable's result would bind it to a "
                  "temporary that dies inside the call: return a reference, or change the signature "
                  "to return by value");
    this->assign_callable(std::forward<F>(function));
  }

  /// @brief Stores a noexcept function pointer.
  void assign(R (*function)(Args...) noexcept) { this->assign_callable(function); }
};

// ---- nullptr comparison / swap (fixed_function) -----------------------------

/// @brief Equality against nullptr: true when empty.
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator==(const fixed_function<Sig, Cap>& f, std::nullptr_t) noexcept {
  return !f;
}
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator==(std::nullptr_t, const fixed_function<Sig, Cap>& f) noexcept {
  return !f;
}
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator!=(const fixed_function<Sig, Cap>& f, std::nullptr_t) noexcept {
  return static_cast<bool>(f);
}
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator!=(std::nullptr_t, const fixed_function<Sig, Cap>& f) noexcept {
  return static_cast<bool>(f);
}

/// @brief ADL swap for two fixed_function objects.
template <typename Sig, std::size_t Cap>
inline void swap(fixed_function<Sig, Cap>& lhs, fixed_function<Sig, Cap>& rhs) noexcept {
  lhs.swap(rhs);
}

// ============================================================================
// fixed_any_invocable
// ============================================================================

/// @brief Move-only owning callable stored in a fixed inline buffer.
///
/// Like fixed_function but accepts non-copyable callables; it is move-only. The
/// callable is stored in an inline buffer of `Capacity` bytes with no heap
/// allocation. Specialized for both `R(Args...)` and `R(Args...) noexcept`.
/// @par Reference invalidation
/// The target lives inside the wrapper. Assigning a new target, `= nullptr`,
/// moving from the wrapper, `swap` and destruction end or move it, so nothing
/// may keep a reference into it across those.
///
/// @tparam Signature The call signature, e.g. `int(float)` or `void() noexcept`.
/// @tparam Capacity Inline storage size in bytes (default 32).
/// @warning A callable larger than `Capacity` fails to compile; `fits<F>`
///          answers the question at compile time.
/// @note Converting from an empty `fixed_function` or `fixed_any_invocable` of
///       another signature or capacity gives an empty one, as `std::function`
///       does; an engaged one is stored as a callable like any other.
/// @note The stored callable must be nothrow move constructible: moving,
///       move-assigning and swapping the wrapper are `noexcept` and relocate
///       it. Every lambda whose captures move without throwing qualifies. One
///       that is not, or that is over-aligned, is not taken by the converting
///       constructors and assignments ("no matching constructor"); `assign`
///       names the condition in a static_assert.
template <typename Signature, std::size_t Capacity = 32>
class fixed_any_invocable;  // primary template, undefined.

// ---- non-noexcept signature -------------------------------------------------

/// @brief fixed_any_invocable specialization for a `R(Args...)` signature.
template <typename R, typename... Args, std::size_t Capacity>
class fixed_any_invocable<R(Args...), Capacity>
    : public detail::fixed_any_invocable_impl<false, Capacity, R, Args...> {
  static_assert(Capacity > 0, "fixed_any_invocable Capacity must be at least 1: a target needs storage");

  using base = detail::fixed_any_invocable_impl<false, Capacity, R, Args...>;

 public:
  using base::operator bool;
  using base::fits;
  using base::has_value;
  using base::reset;
  using base::swap;

  /// @brief Constructs an empty fixed_any_invocable.
  constexpr fixed_any_invocable() noexcept = default;
  /// @brief Constructs an empty fixed_any_invocable.
  constexpr fixed_any_invocable(std::nullptr_t) noexcept : base(nullptr) {}

  /// @brief Constructs from a function pointer.
  /// @pre `function` is non-null. It must fit `Capacity`, checked at compile time.
  fixed_any_invocable(R (*function)(Args...)) : base() { assign(function); }

  /// @brief Constructs from any compatible move-constructible callable.
  /// The decayed callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_any_invocable>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_move_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_any_invocable(F&& function) : base() {
    assign(std::forward<F>(function));
  }

  fixed_any_invocable(const fixed_any_invocable&) = delete;
  fixed_any_invocable& operator=(const fixed_any_invocable&) = delete;
  fixed_any_invocable(fixed_any_invocable&&) noexcept = default;
  fixed_any_invocable& operator=(fixed_any_invocable&&) noexcept = default;
  ~fixed_any_invocable() = default;

  fixed_any_invocable& operator=(std::nullptr_t) noexcept {
    this->reset();
    return *this;
  }

  fixed_any_invocable& operator=(R (*function)(Args...)) {
    assign(function);
    return *this;
  }

  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_any_invocable>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_move_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_any_invocable& operator=(F&& function) {
    assign(std::forward<F>(function));
    return *this;
  }

  /// @brief Invokes the stored callable.
  /// @pre A target must be stored (has_value() is true); else asserts.
  R operator()(Args... args) const {
    METL_HARDEN(this->ops_ != nullptr);
    return this->ops_->invoke(this->storage_ptr(), std::forward<Args>(args)...);
  }

  /// @brief Stores any compatible callable.
  /// The callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F>
  void assign(F&& function) {
    // Every public way of storing a callable comes through here. The wrapper's
    // own move, move-assignment and swap are noexcept and relocate the callable
    // through a type-erased move; a callable whose move throws there would
    // terminate the program. The wrapper cannot make its
    // noexcept depend on what it holds, so the callable is refused instead.
    // Lambdas whose captures move without throwing -- nearly all -- are fine.
    static_assert(!std::is_member_pointer_v<std::decay_t<F>>,
                  "fixed_function / fixed_any_invocable cannot store a member pointer: they call "
                  "their target as f(args...). Wrap it in a lambda");
    static_assert(std::is_nothrow_move_constructible_v<std::decay_t<F>>,
                  "fixed_any_invocable requires a callable that is nothrow move constructible");
    static_assert(
        sizeof(std::decay_t<F>) <= Capacity,
        "callable is larger than the fixed_any_invocable Capacity: raise Capacity, or capture less");
    static_assert(!std::conjunction_v<std::is_invocable<std::decay_t<F>&, Args...>,
                                      detail::invoke_binds_temporary<R, std::decay_t<F>&, Args...>>,
                  "fixed_any_invocable returns a reference, and the callable's result would bind it to a "
                  "temporary that dies inside the call: return a reference, or change the signature "
                  "to return by value");
    this->assign_callable(std::forward<F>(function));
  }

  /// @brief Stores a function pointer.
  void assign(R (*function)(Args...)) { this->assign_callable(function); }
};

// ---- noexcept signature -----------------------------------------------------

/// @brief fixed_any_invocable specialization for a `R(Args...) noexcept` signature.
/// @note Requires a noexcept-invocable callable (enforced by static_assert).
template <typename R, typename... Args, std::size_t Capacity>
class fixed_any_invocable<R(Args...) noexcept, Capacity>
    : public detail::fixed_any_invocable_impl<true, Capacity, R, Args...> {
  static_assert(Capacity > 0, "fixed_any_invocable Capacity must be at least 1: a target needs storage");

  using base = detail::fixed_any_invocable_impl<true, Capacity, R, Args...>;

 public:
  using base::operator bool;
  using base::fits;
  using base::has_value;
  using base::reset;
  using base::swap;

  /// @brief Constructs an empty fixed_any_invocable.
  constexpr fixed_any_invocable() noexcept = default;
  /// @brief Constructs an empty fixed_any_invocable.
  constexpr fixed_any_invocable(std::nullptr_t) noexcept : base(nullptr) {}

  /// @brief Constructs from a noexcept function pointer.
  /// @pre `function` is non-null. It must fit `Capacity`, checked at compile time.
  fixed_any_invocable(R (*function)(Args...) noexcept) : base() { assign(function); }

  /// @brief Constructs from any compatible noexcept-invocable, movable callable.
  /// The decayed callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_any_invocable>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_nothrow_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_move_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_any_invocable(F&& function) : base() {
    assign(std::forward<F>(function));
  }

  fixed_any_invocable(const fixed_any_invocable&) = delete;
  fixed_any_invocable& operator=(const fixed_any_invocable&) = delete;
  fixed_any_invocable(fixed_any_invocable&&) noexcept = default;
  fixed_any_invocable& operator=(fixed_any_invocable&&) noexcept = default;
  ~fixed_any_invocable() = default;

  fixed_any_invocable& operator=(std::nullptr_t) noexcept {
    this->reset();
    return *this;
  }

  fixed_any_invocable& operator=(R (*function)(Args...) noexcept) {
    assign(function);
    return *this;
  }

  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<
                std::conjunction_v<std::negation<std::is_same<Decayed, fixed_any_invocable>>,
                                   std::negation<std::is_member_pointer<Decayed>>,
                                   detail::is_nothrow_invocable_r_without_temporary<R, Decayed&, Args...>,
                                   std::is_move_constructible<Decayed>,
                                   detail::is_storable_callable<Decayed>,
                                   detail::fits_capacity<Decayed, Capacity>>>>
  fixed_any_invocable& operator=(F&& function) {
    assign(std::forward<F>(function));
    return *this;
  }

  /// @brief Invokes the stored callable.
  /// @pre A target must be stored (has_value() is true); else asserts.
  R operator()(Args... args) const noexcept {
    METL_HARDEN(this->ops_ != nullptr);
    return this->ops_->invoke(this->storage_ptr(), std::forward<Args>(args)...);
  }

  /// @brief Stores any compatible callable.
  /// The callable must fit `Capacity` (`fits<F>`); one that does not fails to compile.
  template <typename F>
  void assign(F&& function) {
    // Every public way of storing a callable comes through here. The wrapper's
    // own move, move-assignment and swap are noexcept and relocate the callable
    // through a type-erased move; a callable whose move throws there would
    // terminate the program. The wrapper cannot make its
    // noexcept depend on what it holds, so the callable is refused instead.
    // Lambdas whose captures move without throwing -- nearly all -- are fine.
    static_assert(!std::is_member_pointer_v<std::decay_t<F>>,
                  "fixed_function / fixed_any_invocable cannot store a member pointer: they call "
                  "their target as f(args...). Wrap it in a lambda");
    static_assert(std::is_nothrow_move_constructible_v<std::decay_t<F>>,
                  "fixed_any_invocable requires a callable that is nothrow move constructible");
    static_assert(
        sizeof(std::decay_t<F>) <= Capacity,
        "callable is larger than the fixed_any_invocable Capacity: raise Capacity, or capture less");
    static_assert(!std::conjunction_v<std::is_invocable<std::decay_t<F>&, Args...>,
                                      detail::invoke_binds_temporary<R, std::decay_t<F>&, Args...>>,
                  "fixed_any_invocable returns a reference, and the callable's result would bind it to a "
                  "temporary that dies inside the call: return a reference, or change the signature "
                  "to return by value");
    this->assign_callable(std::forward<F>(function));
  }

  /// @brief Stores a noexcept function pointer.
  void assign(R (*function)(Args...) noexcept) { this->assign_callable(function); }
};

// ---- nullptr comparison / swap (fixed_any_invocable) ------------------------

/// @brief Equality against nullptr: true when empty.
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator==(const fixed_any_invocable<Sig, Cap>& f, std::nullptr_t) noexcept {
  return !f;
}
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator==(std::nullptr_t, const fixed_any_invocable<Sig, Cap>& f) noexcept {
  return !f;
}
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator!=(const fixed_any_invocable<Sig, Cap>& f, std::nullptr_t) noexcept {
  return static_cast<bool>(f);
}
template <typename Sig, std::size_t Cap>
METL_NODISCARD inline bool operator!=(std::nullptr_t, const fixed_any_invocable<Sig, Cap>& f) noexcept {
  return static_cast<bool>(f);
}

/// @brief ADL swap for two fixed_any_invocable objects.
template <typename Sig, std::size_t Cap>
inline void swap(fixed_any_invocable<Sig, Cap>& lhs, fixed_any_invocable<Sig, Cap>& rhs) noexcept {
  lhs.swap(rhs);
}

METL_DETAIL_ABI_END
}  // namespace metl
