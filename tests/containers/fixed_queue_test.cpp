#include "metl_check.hpp"
#include "test_elements.hpp"

#include <cstdint>

#include <metl/fixed_queue.hpp>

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
  metl::fixed_queue<int, 3> queue;
  CHECK(queue.empty());
  CHECK_EQ(queue.capacity(), 3u);

  CHECK(queue.try_push(1));
  CHECK(queue.try_emplace(2));
  CHECK(queue.try_push(3));

  if (CHECK(queue.full())) {
    CHECK_EQ(queue.front(), 1);
    CHECK_EQ(queue.back(), 3);
  }

  CHECK(!queue.try_push(4));

  queue.pop();
  if (CHECK_EQ(queue.size(), 2u)) {
    CHECK_EQ(queue.front(), 2);
  }

  queue.push(4);
  CHECK_EQ(queue.back(), 4);
  CHECK_EQ(queue.front(), 2);

  queue.clear();
  CHECK(queue.empty());

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::fixed_queue<tracker, 2> tracked;
    tracked.emplace(10);
    tracked.push(tracker(20));

    CHECK_EQ(tracked.front().value, 10);
    CHECK_EQ(tracked.back().value, 20);

    tracked.pop();
    CHECK_EQ(tracked.front().value, 20);
  }

  // An rvalue push moves (#776), across a wrap at capacity 2, and a move-only
  // element goes through.
  {
    copy_counted::copies = 0;
    metl::fixed_queue<copy_counted, 2> q;
    for (int k = 0; k < 5; ++k) {
      (void)q.push(copy_counted(k));
      CHECK_EQ(q.front().value, k);
      q.pop();
    }
    CHECK_EQ(copy_counted::copies, 0);
    CHECK_EQ(copy_counted::live, 0);
    CHECK(q.empty());
    metl::fixed_queue<move_only_value, 2> m;
    (void)m.push(move_only_value(1));
    (void)m.push(move_only_value(2));
    m.pop();
    CHECK_EQ(m.front().value, 2);
  }

  // Over-aligned elements, and capacity 1 pushing and popping across the wrap
  // (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::fixed_queue<over_aligned, 2> q;
    (void)q.push(over_aligned{1, {}});
    (void)q.push(over_aligned{2, {}});
    q.pop();
    (void)q.push(over_aligned{3, {}});
    CHECK(on_64(&q.front()));
    CHECK(on_64(&q.back()));
    metl::fixed_queue<int, 1> one;
    for (int k = 0; k < 3; ++k) {
      if (CHECK(one.try_push(k))) {
        CHECK(!one.try_push(k));
        CHECK_EQ(one.front(), k);
        one.pop();
      }
    }
    CHECK(one.empty());
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);
  return metl_test::exit_code();
}
