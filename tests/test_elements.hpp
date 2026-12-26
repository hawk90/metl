#pragma once
// Element types that several tests put into containers. A type goes here only
// when the tests need the same behaviour; one that differs on purpose, in a
// noexcept or a deleted copy, stays in its test.

namespace metl_test {

/// Counts constructions of every kind and destructions; assignments are not counted.
struct tracker {
  inline static int constructions = 0;
  inline static int destructions = 0;

  tracker() : value(0) { ++constructions; }
  explicit tracker(int input) : value(input) { ++constructions; }
  tracker(const tracker& other) : value(other.value) { ++constructions; }
  tracker(tracker&& other) noexcept : value(other.value) { ++constructions; }
  ~tracker() { ++destructions; }

  tracker& operator=(const tracker& other) {
    value = other.value;
    return *this;
  }

  tracker& operator=(tracker&& other) noexcept {
    value = other.value;
    return *this;
  }

  int value;
};

/// Counts the live objects and the copies, by construction or assignment.
struct copy_counted {
  inline static int live = 0;
  inline static int copies = 0;

  int value;
  copy_counted() noexcept : value(0) { ++live; }
  explicit copy_counted(int input) noexcept : value(input) { ++live; }
  copy_counted(const copy_counted& other) noexcept : value(other.value) {
    ++live;
    ++copies;
  }
  copy_counted(copy_counted&& other) noexcept : value(other.value) { ++live; }
  copy_counted& operator=(const copy_counted& other) noexcept {
    value = other.value;
    ++copies;
    return *this;
  }
  copy_counted& operator=(copy_counted&& other) noexcept {
    value = other.value;
    return *this;
  }
  ~copy_counted() { --live; }
};

struct move_only_value {
  int value;
  explicit move_only_value(int input) noexcept : value(input) {}
  move_only_value(const move_only_value&) = delete;
  move_only_value& operator=(const move_only_value&) = delete;
  move_only_value(move_only_value&&) noexcept = default;
  move_only_value& operator=(move_only_value&&) noexcept = default;
  ~move_only_value() = default;
};

/// Reads -2 once moved from and -1 once destroyed.
struct poisoned {
  int value;

  explicit poisoned(int v = 0) noexcept : value(v) {}
  poisoned(const poisoned& o) noexcept : value(o.value) {}
  poisoned(poisoned&& o) noexcept : value(o.value) { o.value = -2; }
  poisoned& operator=(const poisoned& o) noexcept {
    value = o.value;
    return *this;
  }
  poisoned& operator=(poisoned&& o) noexcept {
    value = o.value;
    o.value = -2;
    return *this;
  }
  // Volatile: a plain store to a dying object is a dead store GCC removes at
  // -O2, and a use-after-destroy would then read the old value and pass.
  ~poisoned() { *static_cast<volatile int*>(&value) = -1; }
};

}  // namespace metl_test
