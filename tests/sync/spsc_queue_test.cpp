#include "metl_check.hpp"
#include "test_elements.hpp"

#include <metl/spsc_queue.hpp>

namespace {

using metl_test::tracker;

// Move-only, with no default constructor: try_pop must move the element out,
// and the queue must not build a T it was not given (#770).
struct move_only_value {
  explicit move_only_value(int input) : value(input) {}
  move_only_value(move_only_value&& other) noexcept : value(other.value) { other.value = -1; }
  move_only_value& operator=(move_only_value&& other) noexcept {
    value = other.value;
    other.value = -1;
    return *this;
  }
  move_only_value(const move_only_value&) = delete;
  move_only_value& operator=(const move_only_value&) = delete;
  int value;
};

}  // namespace

int main() {
  // Basic push/pop on a small queue.
  metl::spsc_queue<int, 4> queue;
  CHECK(queue.empty());
  CHECK(!queue.full());
  CHECK_EQ(queue.size_approx(), 0u);
  CHECK_EQ(queue.capacity(), 4u);

  CHECK(queue.try_push(1));
  CHECK(queue.try_push(2));
  CHECK(queue.try_push(3));
  CHECK(queue.try_push(4));

  CHECK(queue.full());
  CHECK(!queue.empty());
  CHECK_EQ(queue.size_approx(), 4u);

  // Pushing into a full queue must fail.
  CHECK(!queue.try_push(5));

  // FIFO order on pop.
  int out = -1;
  CHECK(queue.try_pop(out));
  CHECK_EQ(out, 1);
  CHECK(queue.try_pop(out));
  CHECK_EQ(out, 2);
  CHECK(queue.try_pop(out));
  CHECK_EQ(out, 3);
  CHECK(queue.try_pop(out));
  CHECK_EQ(out, 4);

  // Now empty: pop fails.
  CHECK(!queue.try_pop(out));
  CHECK(queue.empty());

  // Wrap-around exercise: push/pop many times across the bitmask boundary.
  for (int i = 0; i < 100; ++i) {
    CHECK(queue.try_push(i));
    int popped = -1;
    CHECK(queue.try_pop(popped));
    CHECK_EQ(popped, i);
  }

  // try_emplace constructs in place. Use an inner scope so all tracker
  // objects (queue + local) are destroyed before checking the balance.
  tracker::constructions = 0;
  tracker::destructions = 0;
  {
    metl::spsc_queue<tracker, 2> tq;
    CHECK(tq.try_emplace(7));
    CHECK(tq.try_emplace(11));
    CHECK(!tq.try_emplace(99));

    tracker out_t;
    CHECK(tq.try_pop(out_t));
    CHECK_EQ(out_t.value, 7);
    CHECK(tq.try_pop(out_t));
    CHECK_EQ(out_t.value, 11);
  }

  // Destructor of remaining elements: push two, do not pop, let queue dtor clean up.
  {
    metl::spsc_queue<tracker, 2> dq;
    CHECK(dq.try_emplace(1));
    CHECK(dq.try_emplace(2));
    // dq goes out of scope here; both elements must be destructed.
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);

  // Move-only push path via try_push(T&&).
  metl::spsc_queue<int, 2> mq;
  int v = 42;
  CHECK(mq.try_push(static_cast<int&&>(v)));
  int popped_mq = 0;
  CHECK(mq.try_pop(popped_mq));
  CHECK_EQ(popped_mq, 42);

  {
    metl::spsc_queue<move_only_value, 4> move_only_queue;
    move_only_value pushed_value(7);
    CHECK(move_only_queue.try_push(static_cast<move_only_value&&>(pushed_value)));
    CHECK(move_only_queue.try_emplace(8));
    move_only_value popped(0);
    CHECK(move_only_queue.try_pop(popped));
    CHECK_EQ(popped.value, 7);
    CHECK(move_only_queue.try_pop(popped));
    CHECK_EQ(popped.value, 8);
    CHECK(!move_only_queue.try_pop(popped));
  }

  return metl_test::exit_code();
}
