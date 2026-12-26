// Regression tests for the 2026-08-21 audit of the headers that landed after
// the 2026-07-07 audit.
//
// Each block here corresponds to one finding, and each was written by first
// confirming it FAILS against the unfixed code -- a regression test that has
// never been red proves only that it compiles.

// Needs a lock-free compare-and-swap, which ARMv6-M lacks: on Cortex-M0 the
// capability gate must reject it (tools/target/run_qemu_tests.py).
// qemu: needs-cas

#include "metl_check.hpp"

// The guarded cases, which need no CAS, are in sync/guarded_regressions_test.cpp.
#include "metl/mpmc_queue.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace {

/// A type with NO default constructor, which mpmc_queue must not require.
struct no_default {
  int value;
  explicit no_default(int v) noexcept : value(v) {}
  no_default(const no_default&) noexcept = default;
  no_default(no_default&&) noexcept = default;
  no_default& operator=(const no_default&) noexcept = default;
  no_default& operator=(no_default&&) noexcept = default;
  ~no_default() = default;
};

static_assert(!std::is_default_constructible_v<no_default>, "the fixture must not be default-constructible");

/// Counts destructions, so the destructor's in-place cleanup can be checked
/// rather than assumed.
struct counted {
  static int live;
  int value;
  explicit counted(int v = 0) noexcept : value(v) { ++live; }
  counted(const counted& o) noexcept : value(o.value) { ++live; }
  counted(counted&& o) noexcept : value(o.value) { ++live; }
  counted& operator=(const counted&) noexcept = default;
  counted& operator=(counted&&) noexcept = default;
  ~counted() { --live; }
};

int counted::live = 0;

}  // namespace

int main() {
  // ---------------------------------------------------------------------
  // mpmc_queue must not require a default-constructible T.
  // ---------------------------------------------------------------------
  {
    metl::mpmc_queue<no_default, 4> queue;
    CHECK(queue.try_push(no_default{7}));
    CHECK(queue.try_emplace(9));

    no_default out{0};
    CHECK(queue.try_pop(out));
    CHECK_EQ(out.value, 7);
    CHECK(queue.try_pop(out));
    CHECK_EQ(out.value, 9);
    CHECK(!queue.try_pop(out));
  }

  // The destructor must actually destroy what is left, not merely compile.
  counted::live = 0;
  {
    metl::mpmc_queue<counted, 4> queue;
    CHECK(queue.try_emplace(1));
    CHECK(queue.try_emplace(2));
    CHECK(queue.try_emplace(3));
    CHECK_EQ(counted::live, 3);
    // Leaves all three in the queue on purpose: the destructor is what is
    // under test.
  }
  CHECK_EQ(counted::live, 0);

  // And a partially drained queue destroys only what remains.
  counted::live = 0;
  {
    metl::mpmc_queue<counted, 4> queue;
    CHECK(queue.try_emplace(1));
    CHECK(queue.try_emplace(2));
    counted out;
    CHECK(queue.try_pop(out));
    // `out` is live too, so 2 in flight: the popped one and the queued one.
    CHECK_EQ(counted::live, 2);
  }
  CHECK_EQ(counted::live, 0);

  // ---------------------------------------------------------------------
  // size_approx and full on the ordinary path. The index wrap is checked in
  // index_distance_test.cpp.
  // ---------------------------------------------------------------------
  {
    metl::mpmc_queue<int, 4> queue;
    CHECK(queue.empty());
    CHECK_EQ(queue.size_approx(), 0u);

    for (int i = 0; i < 4; ++i) {
      CHECK(queue.try_push(i));
    }
    CHECK_EQ(queue.size_approx(), 4u);
    CHECK(queue.full());
    CHECK(!queue.empty());
    CHECK(!queue.try_push(99));

    int out = 0;
    CHECK(queue.try_pop(out));
    CHECK_EQ(out, 0);
    CHECK_EQ(queue.size_approx(), 3u);
    CHECK(!queue.full());
  }

  return metl_test::exit_code();
}
