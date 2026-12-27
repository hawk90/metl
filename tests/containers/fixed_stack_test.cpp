#include "metl_check.hpp"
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
  CHECK(stack.empty());
  CHECK_EQ(stack.capacity(), 3u);

  CHECK(stack.try_push(1));
  CHECK(stack.try_emplace(2));
  CHECK(stack.try_push(3));

  if (CHECK(stack.full())) {
    CHECK_EQ(stack.top(), 3);
  }

  CHECK(!stack.try_push(4));

  stack.pop();
  if (CHECK_EQ(stack.size(), 2u)) {
    CHECK_EQ(stack.top(), 2);
  }

  stack.push(4);
  CHECK_EQ(stack.top(), 4);

  stack.clear();
  CHECK(stack.empty());

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::fixed_stack<tracker, 2> tracked;
    tracked.emplace(10);
    tracked.push(tracker(20));

    CHECK_EQ(tracked.top().value, 20);

    tracked.pop();
    CHECK_EQ(tracked.top().value, 10);
  }

  // An rvalue push moves (#776), and a move-only element without a default
  // constructor goes through.
  {
    copy_counted::copies = 0;
    metl::fixed_stack<copy_counted, 2> s;
    (void)s.push(copy_counted(1));
    (void)s.push(copy_counted(2));
    CHECK_EQ(copy_counted::copies, 0);
    CHECK_EQ(copy_counted::live, 2);
    CHECK_EQ(s.top().value, 2);
    metl::fixed_stack<move_only_value, 2> m;
    (void)m.push(move_only_value(1));
    (void)m.push(move_only_value(2));
    m.pop();
    CHECK_EQ(m.top().value, 1);
  }

  // Over-aligned elements, and capacity 1 pushing and popping (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::fixed_stack<over_aligned, 2> s;
    (void)s.push(over_aligned{1, {}});
    (void)s.push(over_aligned{2, {}});
    CHECK(on_64(&s.top()));
    metl::fixed_stack<int, 1> one;
    for (int k = 0; k < 3; ++k) {
      if (CHECK(one.try_push(k))) {
        CHECK(!one.try_push(k));
        CHECK_EQ(one.top(), k);
        one.pop();
      }
    }
    CHECK(one.empty());
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);
  return metl_test::exit_code();
}
