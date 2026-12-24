#pragma once

/// @file
/// @brief Progress guarantees for `metl::function_ref` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | construct, assign, `operator bool` | wait-free, bounded |
///   | `operator()` | one indirect call **plus the referent's own cost** |
///
/// A `function_ref` stores a pointer pair and copies nothing, so binding is
/// independent of what it binds to. Invoking costs one indirect call; the referent
/// is not something this header can bound.

#include "metl/config.hpp"
#include "metl/detail/addressof.hpp"
#include "metl/detail/invocable.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

template <typename>
class function_ref;

/// @brief Lightweight non-owning reference to any callable, à la std::function_ref.
///
/// Stores only a pointer to the callable (or function pointer) plus a thunk;
/// never allocates and never copies the target. Modeled on P0792.
/// @warning Non-owning: the referenced callable must outlive the function_ref.
/// @warning Rvalue callables are rejected — the rvalue-binding constructor is
///          deleted to prevent dangling references to temporaries. Bind only to
///          lvalues that outlive the function_ref. Function pointers are exempt.
/// @note Assignment is not atomic: mask an interrupt that may call this
///       function_ref while assigning to it.
template <typename R, typename... Args>
class function_ref<R(Args...)> {
 public:
  /// @brief Constructs an empty function_ref referencing nothing.
  constexpr function_ref() noexcept : storage_(), callback_(nullptr) {}
  /// @brief Constructs an empty function_ref from nullptr.
  constexpr function_ref(std::nullptr_t) noexcept : storage_(), callback_(nullptr) {}

  /// @brief Binds a free-function pointer.
  /// @param function Non-null function pointer to reference.
  constexpr function_ref(R (*function)(Args...)) noexcept : storage_(function), callback_(&invoke_function) {
    METL_HARDEN(function != nullptr);
  }

  /// @brief Binds a function pointer of another signature that is callable as
  ///        this one, such as `int (*)(long)` for `function_ref<int(int)>`.
  /// @param function Non-null function pointer to reference.
  /// @note A lambda of that signature binds too, and `fixed_function` accepts
  ///       both (#316).
  template <
      typename Fp,
      typename = std::enable_if_t<std::is_pointer_v<Fp> && std::is_function_v<std::remove_pointer_t<Fp>> &&
                                  !std::is_convertible_v<Fp, R (*)(Args...)> &&
                                  detail::is_invocable_r_without_temporary_v<R, Fp, Args...>>>
  // Implicit on purpose, like the exact-signature pointer constructor above
  // and std::function_ref: binding at a call site is what function_ref is for.
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  function_ref(Fp function) noexcept
      : storage_(typename storage::converted_tag{}, reinterpret_cast<generic_function>(function)),
        callback_(&invoke_converted<Fp>) {
    METL_HARDEN(function != nullptr);
  }

  // Bind an lvalue callable (const or non-const). Only lvalue references are
  // accepted: F&& is a forwarding reference, so `is_lvalue_reference<F>` is true
  // exactly when the argument is an lvalue. `Referenced` carries the callable's
  // cv-qualification, so the correct (const or non-const) operator() is invoked.
  template <typename F,
            typename Referenced = std::remove_reference_t<F>,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<std::is_lvalue_reference_v<F>>,
            typename = std::enable_if_t<!std::is_same_v<Decayed, function_ref>>,
            typename = std::enable_if_t<!std::is_pointer_v<Decayed>>,
            typename = std::enable_if_t<!std::is_member_pointer_v<Decayed>>,
            typename = std::enable_if_t<detail::is_invocable_r_without_temporary_v<R, Referenced&, Args...>>>
  /// @brief Binds an lvalue callable (const or non-const), preserving cv-qualification.
  /// @param function Lvalue callable to reference; must outlive this function_ref.
  /// @warning Only lvalues bind here; rvalues select the deleted overload below.
  /// @note Binding an empty `fixed_function` or `delegate` gives a non-empty
  ///       `function_ref`, as with std::function_ref: it refers to the object,
  ///       which may be given a target before the call. Calling it while the
  ///       object is empty fails that object's own check.
  // METL_LIFETIME_BOUND: function_ref stores a pointer to `function`; the bound
  // callable must outlive this function_ref. clang diagnoses obvious dangling
  // (a callable that dies before the function_ref) at the call site. This
  // complements the deleted rvalue-binding overload below, which already
  // rejects temporaries outright.
  function_ref(F&& function METL_LIFETIME_BOUND) noexcept
      : storage_(const_cast<void*>(static_cast<const void*>(detail::addressof(function)))),
        callback_(&invoke_object<Referenced>) {}

  /// @brief Deleted rvalue-binding overload.
  /// @warning Rejects temporaries to prevent dangling references. Bind
  ///          only to lvalues that outlive the function_ref. To pass a lambda
  ///          as an argument, name it first: `auto f = [&] {...}; call(f);`.
  // Reject rvalue callables: function_ref would store a pointer to a temporary
  // destroyed at the end of the full-expression (a dangling reference). This is
  // STRICTER than std::function_ref (P0792), which accepts temporaries. Function
  // pointers are unaffected — they use the dedicated pointer constructor above.
  //
  // Accepting rvalues would make `call([] {...})` work, and would rely on
  // METL_LIFETIME_BOUND to catch `function_ref<R()> f = [] {...};`. It does not
  // catch it reliably enough to replace this overload: Clang 21 warns
  // (-Wdangling) for a local variable, a member of a local aggregate and a
  // return, but not for an assignment (`f = [] {...};`), and GCC 16 and MSVC
  // have no such attribute, so there the dangling binding would compile silently.
  template <typename F,
            typename Decayed = std::decay_t<F>,
            typename = std::enable_if_t<!std::is_lvalue_reference_v<F>>,
            typename = std::enable_if_t<!std::is_same_v<Decayed, function_ref>>,
            typename = std::enable_if_t<!std::is_pointer_v<Decayed>>>
  function_ref(F&& function) = delete;

  /// @brief Tests whether a callable is referenced.
  METL_NODISCARD constexpr explicit operator bool() const noexcept { return callback_ != nullptr; }
  /// @brief Tests whether a callable is referenced.
  METL_NODISCARD constexpr bool has_value() const noexcept { return callback_ != nullptr; }

  /// @brief Invokes the referenced callable.
  /// @pre A callable must be bound (has_value() is true); invoking an empty
  ///      function_ref aborts at every hardening level.
  R operator()(Args... args) const {
    METL_HARDEN(callback_ != nullptr);
    return callback_(storage_, std::forward<Args>(args)...);
  }

 private:
  // Two-pointer layout à la std::function_ref (P0792): a single word holding
  // EITHER the bound object's address OR a function pointer (of the exact
  // signature, or a converted one), plus the thunk. The thunk selects the
  // active union member per binding kind, so the cases never share storage and no dead slot is threaded
  // through calls.
  //
  // A union (not a shared `void*`) is required: casting between an object
  // `void*` and a function-pointer type is not portable. The active member is
  // always read back through the SAME member it was written through
  // (invoke_function reads `function`, invoke_converted reads `converted`,
  // invoke_object reads `object`), so this is well-defined — no cross-member
  // type punning.
  // `void (*)()` is the conventional "any function" pointer: the compilers do
  // not warn on a cast to or from it, as they do between two other signatures.
  using generic_function = void (*)();

  union storage {
    void* object;
    R (*function)(Args...);
    generic_function converted;
    constexpr storage() noexcept : object(nullptr) {}
    constexpr explicit storage(void* obj) noexcept : object(obj) {}
    constexpr explicit storage(R (*fn)(Args...)) noexcept : function(fn) {}
    // Tagged: for function_ref<void()>, generic_function is the signature's own
    // pointer type, and an untagged overload would collide with the one above.
    struct converted_tag {};
    constexpr storage(converted_tag, generic_function fn) noexcept : converted(fn) {}
  };

  using callback_type = R (*)(storage, Args&&...);

  // No null check: the pointer constructor, the only one that installs this
  // thunk, refuses a null pointer.
  static R invoke_function(storage bound, Args&&... args) {
    return bound.function(std::forward<Args>(args)...);
  }

  // A pointer stored by the converting constructor, read back as the type it
  // was: a function pointer converted to another function pointer type and
  // back is the original pointer.
  template <typename Fp>
  static R invoke_converted(storage bound, Args&&... args) {
    const Fp function = reinterpret_cast<Fp>(bound.converted);
    if constexpr (std::is_void_v<R>) {
      (void)function(std::forward<Args>(args)...);
    } else {
      // The constructor admitted the pointer because its result converts
      // implicitly to R; the cast only states that conversion, so a consumer's
      // -Wconversion does not flag it inside this header.
      return static_cast<R>(function(std::forward<Args>(args)...));
    }
  }

  // Referenced carries cv-qualification, so a const callable dispatches to its
  // const operator() and a non-const callable to its non-const operator().
  template <typename Referenced>
  static R invoke_object(storage bound, Args&&... args) {
    auto* function = static_cast<Referenced*>(bound.object);
    if constexpr (std::is_void_v<R>) {
      // Discard a value-returning callable's result in a `void` signature.
      (void)(*function)(std::forward<Args>(args)...);
    } else {
      return (*function)(std::forward<Args>(args)...);
    }
  }

  storage storage_;
  callback_type callback_;
};

METL_DETAIL_ABI_END
}  // namespace metl
