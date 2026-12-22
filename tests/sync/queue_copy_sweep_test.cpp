// A push that copies, and throws, leaves a queue as it was (#813).
//
// spsc_queue and mpmc_queue require a nothrow move, so only a copy made by the
// push can throw. The copying pushes run on a queue of every length, at every
// position of the ring, with a throw at every step. What must hold: a throw
// publishes nothing and claims nothing, the queue gives back what it held in
// order, it can still be filled, and no element is leaked or destroyed twice.
//
// One thread only; the memory order is not in scope.

#include "metl_check.hpp"

#include <cstddef>
#include <cstdio>

#include <metl/mpmc_queue.hpp>
#include <metl/spsc_queue.hpp>

#if METL_NO_EXCEPTIONS
int main() {
  return metl_test::skip("queue_copy_sweep_test", "needs exceptions");
}
#else

#include "sweep_element.hpp"

namespace {

using namespace sweep;  // NOLINT(google-build-using-namespace)

using item = element<false>;
constexpr int kCapacity = 4;

template <typename Q>
void sweep_push(const char* name, bool (*push)(Q&, const item&)) {
  int mistakes = 0;
  int threw_count = 0;
  g_mistakes = 0;
  for (int offset = 0; offset < kCapacity; ++offset) {
    for (int length = 0; length <= kCapacity; ++length) {
      bool threw = true;
      for (int step = 0; threw; ++step) {
        threw = false;
        {
          Q queue;
          item out(0);
          for (int i = 0; i < offset; ++i) {
            mistakes += queue.try_push(item(1)) && queue.try_pop(out) ? 0 : 1;
          }
          for (int i = 0; i < length; ++i) {
            mistakes += queue.try_push(item(10 + i)) ? 0 : 1;
          }
          const item value(99);
          const std::size_t before = alive();
          bool pushed = false;
          g_countdown = step;
          try {
            pushed = push(queue, value);
          } catch (int) {
            threw = true;
            ++threw_count;
          }
          g_countdown = -1;
          mistakes += pushed == (!threw && length < kCapacity) ? 0 : 1;
          mistakes += alive() == before + (pushed ? 1 : 0) ? 0 : 1;
          mistakes += value.id == 99 ? 0 : 1;
          // Fill it, then take everything out in order.
          int filled = length + (pushed ? 1 : 0);
          while (queue.try_push(item(50 + filled))) {
            ++filled;
          }
          mistakes += filled == kCapacity ? 0 : 1;
          for (int i = 0; i < kCapacity; ++i) {
            const int expected = i < length ? 10 + i : (pushed && i == length ? 99 : 50 + i);
            mistakes += queue.try_pop(out) && out.id == expected ? 0 : 1;
          }
          mistakes += queue.try_pop(out) ? 1 : 0;
          mistakes += queue.try_push(item(7)) ? 0 : 1;  // left for the queue's destructor
        }
        retire_the_rest();
      }
    }
  }
  if (mistakes + g_mistakes != 0 || threw_count == 0) {
    std::fprintf(stderr,
                 "  %s: %d mistakes, %d destroyed twice or leaked, %d throws\n",
                 name,
                 mistakes,
                 g_mistakes,
                 threw_count);
    CHECK(false);
  }
}

template <typename Q>
void sweep_queue(const char* name) {
  sweep_push<Q>(name, [](Q& q, const item& value) { return q.try_push(value); });
  sweep_push<Q>(name, [](Q& q, const item& value) { return q.try_emplace(value); });
}

}  // namespace

int main() {
  sweep_queue<metl::spsc_queue<item, kCapacity>>("spsc_queue");
  sweep_queue<metl::mpmc_queue<item, kCapacity>>("mpmc_queue");
  return metl_test::exit_code();
}

#endif  // METL_NO_EXCEPTIONS
