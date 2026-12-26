#include "test_elements.hpp"

#include <cstdint>

#include <metl/fixed_stack.hpp>

namespace {

// An element aligned to 64 bytes, exactly 64 bytes long so no compiler pads it.
// Every slot must start on a 64-byte boundary, wherever it sits (#776).
struct alignas(64) over_aligned {
  int value;
  unsigned char pad[60];
};
static_assert(sizeof(over_aligned) == 64 && alignof(over_aligned) == 64, "over_aligned layout");
inline bool on_64(const void* p) {
  return reinterpret_cast<std::uintptr_t>(p) % 64 == 0;
}

// `copy_counted` counts copies apart from moves, so an operation that copies where it should
// move shows at run time (#776); `move_only_value` makes the same point at
// compile time and has no default constructor.
using metl_test::copy_counted;
using metl_test::move_only_value;
using metl_test::tracker;

}  // namespace

int main() {
  metl::fixed_stack<int, 3> stack;
  if (!stack.empty() || stack.capacity() != 3) {
    return 1;
  }

  if (!stack.try_push(1) || !stack.try_emplace(2) || !stack.try_push(3)) {
    return 2;
  }

  if (!stack.full() || stack.top() != 3) {
    return 3;
  }

  if (stack.try_push(4)) {
    return 4;
  }

  stack.pop();
  if (stack.size() != 2 || stack.top() != 2) {
    return 5;
  }

  stack.push(4);
  if (stack.top() != 4) {
    return 6;
  }

  stack.clear();
  if (!stack.empty()) {
    return 7;
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::fixed_stack<tracker, 2> tracked;
    tracked.emplace(10);
    tracked.push(tracker(20));

    if (tracked.top().value != 20) {
      return 8;
    }

    tracked.pop();
    if (tracked.top().value != 10) {
      return 9;
    }
  }

  // An rvalue push moves (#776), and a move-only element without a default
  // constructor goes through.
  {
    copy_counted::copies = 0;
    metl::fixed_stack<copy_counted, 2> s;
    (void)s.push(copy_counted(1));
    (void)s.push(copy_counted(2));
    if (copy_counted::copies != 0 || copy_counted::live != 2 || s.top().value != 2) {
      return 11;
    }
    metl::fixed_stack<move_only_value, 2> m;
    (void)m.push(move_only_value(1));
    (void)m.push(move_only_value(2));
    m.pop();
    if (m.top().value != 1) {
      return 12;
    }
  }

  // Over-aligned elements, and capacity 1 pushing and popping (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::fixed_stack<over_aligned, 2> s;
    (void)s.push(over_aligned{1, {}});
    (void)s.push(over_aligned{2, {}});
    if (!on_64(&s.top())) {
      return 13;
    }
    metl::fixed_stack<int, 1> one;
    for (int k = 0; k < 3; ++k) {
      if (!one.try_push(k) || one.try_push(k) || one.top() != k) {
        return 14;
      }
      one.pop();
    }
    if (!one.empty()) {
      return 15;
    }
  }

  return tracker::constructions == tracker::destructions ? 0 : 10;
}
