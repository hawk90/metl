#pragma once

/// @file
/// @brief Progress guarantees for `metl::delegate` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | `bind`, `from_function`, `operator bool`, `has_value` | wait-free, bounded |
///   | `operator()` | one indirect call **plus the target's own cost** |
///
/// A delegate stores two pointers and copies nothing, so binding and rebinding do
/// not depend on the target. Invoking it costs one indirect call; what that call
/// does is the target's business, and this header does not bound it.

#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"

#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

template <typename>
class delegate;

/// @brief Non-owning, fixed-size callable reference (free function or member).
///
/// Stores only an object pointer plus a static thunk, so it never allocates and
/// holds a reference — not a copy — of the bound target. Construct via the
/// static `from_function` / `bind` helpers, which take the target as a template
/// non-type parameter for zero-overhead dispatch.
/// @warning Non-owning: the bound object must outlive the delegate. A default
///          or nullptr-constructed delegate is empty and must not be called.
/// @note Assignment is not atomic: mask an interrupt that may call this delegate
///       while assigning to it.
template <typename R, typename... Args>
class delegate<R(Args...)> {
 public:
  /// @brief Constructs an empty delegate bound to nothing.
  constexpr delegate() noexcept : object_(nullptr), callback_(nullptr) {}
  /// @brief Constructs an empty delegate from nullptr.
  constexpr delegate(std::nullptr_t) noexcept : object_(nullptr), callback_(nullptr) {}

  /// @brief Binds a free function supplied as a template parameter.
  /// @return A delegate invoking the given free function.
  template <R (*Function)(Args...)>
  METL_NODISCARD static constexpr delegate from_function() noexcept {
    return delegate(nullptr, &invoke_function<Function>);
  }

  /// @brief Binds a non-const member function to an instance.
  /// @param instance Object whose member is called; must outlive the delegate.
  /// @return A delegate invoking `Method` on `instance`.
  template <typename T, R (T::*Method)(Args...)>
  METL_NODISCARD static constexpr delegate bind(T& instance METL_LIFETIME_BOUND) noexcept {
    return delegate(static_cast<void*>(detail::addressof(instance)), &invoke_method<T, Method>);
  }

  /// @brief Binds a const member function to an instance.
  /// @param instance Object whose const member is called; must outlive the delegate.
  /// @return A delegate invoking const `Method` on `instance`.
  template <typename T, R (T::*Method)(Args...) const>
  METL_NODISCARD static constexpr delegate bind(const T& instance METL_LIFETIME_BOUND) noexcept {
    return delegate(const_cast<void*>(static_cast<const void*>(detail::addressof(instance))),
                    &invoke_const_method<T, Method>);
  }

  /// @brief Refused: binding a temporary would leave the delegate dangling.
  ///
  /// `const T&` above also binds an rvalue, and METL_LIFETIME_BOUND only warns
  /// on clang, so `bind<S, &S::get>(make_s())` compiled on GCC and called
  /// through a destroyed object. Bind a named object instead.
  template <typename T, R (T::*Method)(Args...) const>
  static delegate bind(const T&&) noexcept {
    static_assert(sizeof(T) == 0,
                  "delegate::bind cannot take a temporary: the delegate would call through a "
                  "destroyed object. Bind a named object that outlives the delegate");
    return delegate{};
  }

  /// @brief Tests whether a target is bound.
  METL_NODISCARD constexpr explicit operator bool() const noexcept { return callback_ != nullptr; }
  /// @brief Tests whether a target is bound.
  METL_NODISCARD constexpr bool has_value() const noexcept { return callback_ != nullptr; }

  /// @brief Invokes the bound target.
  /// @pre A target must be bound (has_value() is true); calling an empty
  ///      delegate aborts at every hardening level.
  R operator()(Args... args) const {
    METL_HARDEN(callback_ != nullptr);
    return callback_(object_, std::forward<Args>(args)...);
  }

 private:
  using callback_type = R (*)(void*, Args&&...);

  constexpr delegate(void* object, callback_type callback) noexcept : object_(object), callback_(callback) {}

  template <R (*Function)(Args...)>
  static R invoke_function(void*, Args&&... args) {
    return Function(std::forward<Args>(args)...);
  }

  template <typename T, R (T::*Method)(Args...)>
  static R invoke_method(void* object, Args&&... args) {
    return (static_cast<T*>(object)->*Method)(std::forward<Args>(args)...);
  }

  template <typename T, R (T::*Method)(Args...) const>
  static R invoke_const_method(void* object, Args&&... args) {
    return (static_cast<const T*>(object)->*Method)(std::forward<Args>(args)...);
  }

  void* object_;
  callback_type callback_;
};

METL_DETAIL_ABI_END
}  // namespace metl
