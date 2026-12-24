#pragma once

// Notices, at METL_HARDENING_DEBUG, element code that changes the container
// running it (#843). At the other levels every macro here is empty.
//
// `running` is written by functions that may change the container only. Two
// threads may look things up in a const container at once, so a const function
// compares `changes` before and after instead of writing.

#include "metl/config.hpp"
#include "metl/detail/abi.hpp"

#include <cstdint>

#if METL_HARDENING >= METL_HARDENING_DEBUG
namespace metl {
METL_DETAIL_ABI_BEGIN
namespace detail {

enum class element_code : std::uint8_t { none, any, removed };

struct in_use {
  constexpr in_use() noexcept = default;
  constexpr in_use(const in_use&) noexcept {}
  constexpr in_use& operator=(const in_use&) noexcept { return *this; }

  void inserts() noexcept {
    METL_HARDEN(running == element_code::none);
    ++changes;
  }
  void removes() noexcept {
    METL_HARDEN(running != element_code::any);
    ++changes;
  }

  element_code running = element_code::none;
  std::uint16_t changes = 0;
};

class running_scope {
 public:
  running_scope(in_use& state, element_code code) noexcept : state_(state), before_(state.running) {
    state_.running = code;
  }
  ~running_scope() { state_.running = before_; }
  running_scope(const running_scope&) = delete;
  running_scope& operator=(const running_scope&) = delete;
  void become(element_code code) noexcept { state_.running = code; }

 private:
  in_use& state_;
  element_code before_;
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
#define METL_DETAIL_IN_USE_MEMBER ::metl::detail::in_use in_use_state;
#define METL_DETAIL_INSERTS(object) (object).in_use_state.inserts();
#define METL_DETAIL_REMOVES(object) (object).in_use_state.removes();
#define METL_DETAIL_RUNS(name, object, code) \
  ::metl::detail::running_scope name((object).in_use_state, ::metl::detail::element_code::code);
#define METL_DETAIL_RUNS_NOW(name, code) name.become(::metl::detail::element_code::code);
#define METL_DETAIL_READS(name, object) const std::uint16_t name = (object).in_use_state.changes;
#define METL_DETAIL_READ(name, object) METL_HARDEN(name == (object).in_use_state.changes);
#else
#define METL_DETAIL_IN_USE_MEMBER
#define METL_DETAIL_INSERTS(object)
#define METL_DETAIL_REMOVES(object)
#define METL_DETAIL_RUNS(name, object, code)
#define METL_DETAIL_RUNS_NOW(name, code)
#define METL_DETAIL_READS(name, object)
#define METL_DETAIL_READ(name, object)
#endif
