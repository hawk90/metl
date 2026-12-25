#pragma once
/// @file
/// @brief A container's destructor, trivial when its elements' is (#271).
///
/// An object at namespace scope with a non-trivial destructor registers it
/// through `__cxa_atexit`: code and start-up work for a destructor that firmware
/// never runs. A container of `int` has nothing to destroy, so it must not have
/// one. C++20 would put a `requires` clause on the destructor; C++17 selects a
/// base class instead.
///
/// At METL_HARDENING_DEBUG the containers with an `in_use` mark keep a destructor,
/// which checks it (detail/in_use.hpp).
///
/// `Core` holds the elements, destroys none of them itself, and has `clear()`.
///
/// Progress guarantee: the destructor's cost is that of `Core::clear()`.
#include "metl/detail/abi.hpp"

namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

/// @tparam Trivial Whether every element's destructor is trivial.
template <typename Core, bool Trivial>
class destroy_layer : public Core {
 public:
  using Core::Core;
};

template <typename Core>
class destroy_layer<Core, false> : public Core {
 public:
  using Core::Core;
  constexpr destroy_layer() = default;
  ~destroy_layer() { this->clear(); }
  destroy_layer(const destroy_layer&) = delete;
  destroy_layer& operator=(const destroy_layer&) = delete;
  destroy_layer(destroy_layer&&) = delete;
  destroy_layer& operator=(destroy_layer&&) = delete;
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
