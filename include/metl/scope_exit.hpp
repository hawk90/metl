#pragma once

/// @file
/// @brief Progress guarantees for `metl::scope_exit` (docs/SCOPE.md section 1).
///
///   | Operation | Guarantee |
///   |-----------|-----------|
///   | construct, `release` | wait-free, bounded |
///   | the destructor | **bounded by the function you gave it** |
///
/// Constructing stores the callable and a flag; `release` clears the flag. The
/// destructor runs the callable if it is still armed, so the cost of leaving the
/// scope is the cost of that function -- which is yours to bound. It must also be
/// `noexcept`, and a `static_assert` enforces that.

#include "metl/compiler.hpp"
#include "metl/config.hpp"
#include "metl/detail/copy_move_gate.hpp"

#include <type_traits>
#include <utility>

namespace metl {
METL_DETAIL_ABI_BEGIN

/// @brief RAII cleanup guard that runs a stored callable when the scope ends.
///
/// Inspired by folly::ScopeGuard and absl::Cleanup. Owns the callable by value
/// and, unless disarmed, invokes it exactly once from the destructor. Move
/// transfers the armed state; copy and assignment are disabled.
/// @tparam F Callable type stored by value; MUST be noexcept-invocable.
/// @warning The stored callable must be noexcept because the destructor is
///          noexcept; a static_assert on the class enforces this.
// METL_NODISCARD on the class: an unnamed `scope_exit(...);` is a temporary
// that runs its callable at the semicolon, not at the end of the scope (#640).
// The move constructor is the gated one below, which clang-tidy does not
// recognize as such (detail/copy_move_gate.hpp).
template <typename F>
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions)
class METL_NODISCARD scope_exit {
  static_assert(noexcept(std::declval<F&>()()),
                "metl::scope_exit requires the stored callable to be noexcept");

  // Declared ahead of the noexcept-specifiers that name them: GCC 10 and
  // older do not look ahead in the class there.
  template <typename G>
  static constexpr bool nothrow_store =
      std::is_nothrow_constructible_v<F, G> || std::is_nothrow_constructible_v<F, G&>;

  // What func_ is built from: the forwarded callable when that cannot throw,
  // else an lvalue, so a throwing construction leaves `func` usable.
  template <typename G>
  using store_as = std::conditional_t<std::is_nothrow_constructible_v<F, G>, G, std::remove_reference_t<G>&>;

  // What the move constructor builds func_ from, and whether it has one.
  using move_source = std::conditional_t<std::is_nothrow_move_constructible_v<F>, F&&, const F&>;
  static constexpr bool movable = std::is_nothrow_move_constructible_v<F> || std::is_copy_constructible_v<F>;

 public:
  /// @brief Construct an armed guard owning a copy/move of the callable.
  /// @param func Callable to invoke at scope exit.
  /// @note As P0052's `scope_exit`: `func` is moved in only when that cannot
  ///       throw, and otherwise copied, so it is still intact if storing it
  ///       throws. Then `func()` runs -- the cleanup the guard was built for
  ///       still happens -- and the exception propagates. noexcept exactly
  ///       when storing the callable is.
  template <typename G, typename = std::enable_if_t<!std::is_same_v<std::decay_t<G>, scope_exit>>>
  explicit scope_exit(G&& func) noexcept(nothrow_store<G>)
#if !METL_NO_EXCEPTIONS
      try
#endif
      : func_(std::forward<store_as<G>>(func)), active_(true) {
  }
#if !METL_NO_EXCEPTIONS
  catch (...) {
    // Only reachable when storing can throw. Compiled only then, too, so a
    // const callable whose operator() is not const still binds when storing
    // it cannot fail (#316).
    if constexpr (!nothrow_store<G>) {
      static_cast<void>(func());  // a callable's result is dropped, [[nodiscard]] or not
    }
  }
#endif

  /// @brief Move constructor; transfers the armed state and disarms the source.
  /// @note As P0052's `scope_exit`: the callable is moved only when that
  ///       cannot throw, and otherwise copied, so a throw leaves `other` armed
  ///       with its callable intact. A callable that can only be moved, by a
  ///       move that can throw, leaves the guard without a move constructor,
  ///       and cannot be passed to the constructor above either.
  // The gated move constructor, not a conversion (detail/copy_move_gate.hpp).
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor)
  scope_exit(detail::gated_param<movable, scope_exit&&, 1> other) noexcept(
      std::is_nothrow_move_constructible_v<F> || std::is_nothrow_copy_constructible_v<F>)
      : func_(static_cast<move_source>(other.func_)), active_(other.active_) {
    other.active_ = false;
  }

  scope_exit(const scope_exit&) = delete;
  scope_exit& operator=(const scope_exit&) = delete;
  scope_exit& operator=(scope_exit&&) = delete;

  /// @brief Invokes the stored callable if the guard is still armed.
  ~scope_exit() noexcept {
    if (active_) {
      static_cast<void>(func_());  // a callable's result is dropped, [[nodiscard]] or not
    }
  }

  /// @brief Disarms the guard so the cleanup function will not be invoked.
  void release() noexcept { active_ = false; }

  /// @brief Returns whether the guard is still armed.
  /// @return true while the callable is scheduled to run at scope exit.
  METL_NODISCARD bool active() const noexcept { return active_; }

 private:
  F func_;
  bool active_;
};

/// @brief CTAD deduction guide so callers can write `scope_exit guard(lambda);`.
template <typename F>
scope_exit(F) -> scope_exit<F>;

/// @brief Convenience factory that builds a scope_exit with a decayed callable.
/// @param func Callable to invoke at scope exit.
/// @return An armed scope_exit owning a decayed copy of `func`.
template <typename F>
METL_NODISCARD auto make_scope_exit(F&& func) noexcept(
    std::is_nothrow_constructible_v<scope_exit<std::decay_t<F>>, F>) -> scope_exit<std::decay_t<F>> {
  return scope_exit<std::decay_t<F>>(std::forward<F>(func));
}

namespace detail {

// Tag dispatch helper so METL_SCOPE_EXIT can write `auto var = ... + [&]() {...};`.
struct scope_exit_tag {};

template <typename F>
auto operator+(scope_exit_tag,
               F&& func) noexcept(std::is_nothrow_constructible_v<scope_exit<std::decay_t<F>>, F>)
    -> scope_exit<std::decay_t<F>> {
  return scope_exit<std::decay_t<F>>(std::forward<F>(func));
}

}  // namespace detail

METL_DETAIL_ABI_END
}  // namespace metl

#define METL_DETAIL_SCOPE_EXIT_CONCAT_INNER(a, b) a##b
#define METL_DETAIL_SCOPE_EXIT_CONCAT(a, b) METL_DETAIL_SCOPE_EXIT_CONCAT_INNER(a, b)

// Creates an anonymous RAII guard executing `expr` when the enclosing
// scope ends. The expression is wrapped in a noexcept lambda capturing
// by reference. Usage: METL_SCOPE_EXIT(file.close());
//
// The guard is named after __LINE__, so two on one line do not compile.
// __COUNTER__ would allow that, but it is not standard C++: clang 22+ reports
// it under -Wpedantic as a C2y extension, which broke -Werror builds.
#define METL_SCOPE_EXIT(...)                                       \
  auto METL_DETAIL_SCOPE_EXIT_CONCAT(metl_scope_exit_, __LINE__) = \
      ::metl::detail::scope_exit_tag{} + [&]() noexcept { __VA_ARGS__; }
