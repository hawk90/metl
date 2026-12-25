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
  in_use(const in_use&) = delete;  // a container copies its elements, not its state
  in_use& operator=(const in_use&) = delete;
  // Element code destroyed the container that runs it. Checked here because a
  // container of trivial elements has no destructor of its own (#271); at this
  // level it therefore has one.
  ~in_use() {
    METL_HARDEN(running != element_code::any);
    ++changes;  // for a const function, which compares it when the element code returns
  }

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

// Two containers a const function compares, and what each had changed by then.
class unchanged_pair {
 public:
  unchanged_pair(const in_use& left, const in_use& right) noexcept
      : left_(left), right_(right), left_seen_(left.changes), right_seen_(right.changes) {}
  void check() const noexcept {
    METL_HARDEN(left_seen_ == left_.changes);
    METL_HARDEN(right_seen_ == right_.changes);
  }

 private:
  const in_use& left_;
  const in_use& right_;
  std::uint16_t left_seen_;
  std::uint16_t right_seen_;
};

}  // namespace detail
METL_DETAIL_ABI_END
}  // namespace metl
#define METL_DETAIL_IN_USE_MEMBER      \
  ::metl::detail::in_use in_use_state; \
  METL_DETAIL_IN_USE_OF(*this)
// For a container that has them in a private base.
#define METL_DETAIL_IN_USE_FROM(base) \
  using base::in_use_state;           \
  using base::in_use_now;
// For a container whose elements, and so the state, live in `object`.
#define METL_DETAIL_IN_USE_OF(object)                         \
  const ::metl::detail::in_use& in_use_now() const noexcept { \
    return (object).in_use_state;                             \
  }
#define METL_DETAIL_INSERTS(object) (object).in_use_state.inserts();
#define METL_DETAIL_REMOVES(object) (object).in_use_state.removes();
#define METL_DETAIL_RUNS(name, object, code) \
  ::metl::detail::running_scope name((object).in_use_state, ::metl::detail::element_code::code);
#define METL_DETAIL_RUNS_NOW(name, code) name.become(::metl::detail::element_code::code);
#define METL_DETAIL_READS(name, object) const std::uint16_t name = (object).in_use_state.changes;
#define METL_DETAIL_READ(name, object) METL_HARDEN(name == (object).in_use_state.changes);
// The value of an expression that compares elements of two const containers.
#define METL_DETAIL_COMPARES(left, right, ...)                                             \
  ([&] {                                                                                   \
    const ::metl::detail::unchanged_pair watch((left).in_use_now(), (right).in_use_now()); \
    const auto result = (__VA_ARGS__);                                                     \
    watch.check();                                                                         \
    return result;                                                                         \
  }())
#else
#define METL_DETAIL_IN_USE_MEMBER
#define METL_DETAIL_IN_USE_OF(object)
#define METL_DETAIL_IN_USE_FROM(base)
#define METL_DETAIL_INSERTS(object)
#define METL_DETAIL_REMOVES(object)
#define METL_DETAIL_RUNS(name, object, code)
#define METL_DETAIL_RUNS_NOW(name, code)
#define METL_DETAIL_READS(name, object)
#define METL_DETAIL_READ(name, object)
#define METL_DETAIL_COMPARES(left, right, ...) (__VA_ARGS__)
#endif
