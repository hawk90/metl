#include "metl_check.hpp"
#include "test_elements.hpp"

#include <algorithm>
#include <cstdint>
#include <type_traits>

#include <metl/fixed_deque.hpp>

namespace {

// as_spans() must name the same objects as at(), in the same order (#823), with
// the first span reaching as far as the storage allows.
template <typename Ring>
bool spans_match(Ring& ring) {
  const auto spans = ring.as_spans();
  if (spans.first.size() + spans.second.size() != ring.size()) {
    return false;
  }
  if (spans.first.empty() && !ring.empty()) {
    return false;
  }
  for (std::size_t i = 0; i < ring.size(); ++i) {
    const std::size_t run = spans.first.size();
    const auto* const seen = i < run ? spans.first.data() + i : spans.second.data() + (i - run);
    if (seen != &ring.at(i)) {
      return false;
    }
  }
  return true;
}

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
  metl::fixed_deque<int, 4> deque;
  CHECK(deque.empty());
  CHECK_EQ(deque.capacity(), 4u);

  CHECK(deque.try_push_back(2));
  CHECK(deque.try_push_front(1));
  CHECK(deque.try_push_back(3));

  if (CHECK_EQ(deque.size(), 3u)) {
    CHECK_EQ(deque.front(), 1);
    CHECK_EQ(deque.back(), 3);
    CHECK_EQ(deque[1], 2);
    CHECK_EQ(deque.at(1), 2);
  }

  deque.push_front(0);
  if (CHECK(deque.full())) {
    CHECK_EQ(deque.front(), 0);
    CHECK_EQ(deque.back(), 3);
  }

  CHECK(!deque.try_push_back(4));

  deque.pop_front();
  deque.pop_back();
  if (CHECK_EQ(deque.size(), 2u)) {
    CHECK_EQ(deque.front(), 1);
    CHECK_EQ(deque.back(), 2);
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::fixed_deque<tracker, 3> tracked;
    tracked.emplace_back(10);
    tracked.emplace_front(5);
    tracked.emplace_back(20);

    if (CHECK_EQ(tracked.size(), 3u)) {
      CHECK_EQ(tracked.front().value, 5);
      CHECK_EQ(tracked.back().value, 20);
      CHECK_EQ(tracked[1].value, 10);
    }

    tracked.clear();
  }

  // ---- iteration ------------------------------------------------------------
  // fixed_deque can grow at the front, so its logical order is the one that
  // wraps most readily; iteration has to follow it rather than the storage.
  {
    metl::fixed_deque<int, 4> d;
    CHECK(d.try_push_back(2));
    CHECK(d.try_push_back(3));
    d.emplace_front(1);  // front insertion moves head backwards, wrapping it

    int walked = 0;
    for (int value : d) {
      walked = walked * 10 + value;
    }
    CHECK_EQ(walked, 123);

    int reversed = 0;
    for (auto it = d.rbegin(); it != d.rend(); ++it) {
      reversed = reversed * 10 + *it;
    }
    CHECK_EQ(reversed, 321);

    const metl::fixed_deque<int, 4>& cd = d;
    CHECK(!(cd.begin() == cd.end()));
    CHECK_EQ(static_cast<int>(cd.cend() - cd.cbegin()), 3);

    // Random access, and a standard algorithm that needs it.
    CHECK(std::is_sorted(d.begin(), d.end()));
    CHECK_EQ(*std::max_element(d.begin(), d.end()), 3);
    CHECK_EQ(*(d.end() - 1), 3);
    CHECK_EQ(d.begin()[1], 2);

    // Two deques with the same contents: equal indices, different containers.
    metl::fixed_deque<int, 4> twin;
    for (int v = 1; v <= 3; ++v) {
      twin.push_back(v);
    }
    CHECK(!(d.begin() == twin.begin()));
    CHECK(!(d.end() == twin.end()));
    CHECK(!(d.cbegin() == twin.cbegin()));
    CHECK(d.begin() != twin.begin());

    metl::fixed_deque<int, 4>::const_iterator converted = d.begin();
    CHECK_EQ(*converted, 1);
  }

  // rvalue pushes at either end move (#776), and a move-only element goes through.
  {
    copy_counted::copies = 0;
    metl::fixed_deque<copy_counted, 3> d;
    (void)d.push_front(copy_counted(1));
    (void)d.push_back(copy_counted(2));
    (void)d.push_front(copy_counted(0));
    CHECK_EQ(copy_counted::copies, 0);
    CHECK_EQ(copy_counted::live, 3);
    CHECK_EQ(d.front().value, 0);
    CHECK_EQ(d.back().value, 2);
    metl::fixed_deque<move_only_value, 2> m;
    (void)m.push_front(move_only_value(1));
    (void)m.push_back(move_only_value(2));
    CHECK_EQ(m.front().value, 1);
    CHECK_EQ(m.back().value, 2);
  }

  // Over-aligned elements stay on their alignment after the ring wraps (#776).
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::fixed_deque<over_aligned, 3> d;
    for (int k = 0; k < 3; ++k) {
      (void)d.push_back(over_aligned{k, {}});
    }
    d.pop_front();
    d.pop_front();
    (void)d.push_back(over_aligned{3, {}});
    (void)d.push_front(over_aligned{4, {}});  // slots now wrap both ways
    for (const over_aligned& e : d) {
      CHECK(on_64(&e));
    }
  }

  // as_spans when push_front made the ring wrap (#823).
  {
    metl::fixed_deque<int, 5> d;
    (void)d.push_back(2);
    (void)d.push_back(3);
    CHECK(spans_match(d));
    CHECK(d.as_spans().second.empty());
    (void)d.push_front(1);
    const auto spans = d.as_spans();
    CHECK(spans_match(d));
    CHECK_EQ(spans.first.size(), 1u);
    CHECK_EQ(spans.second.size(), 2u);
    d.pop_back();
    d.pop_back();
    CHECK(spans_match(d));
    CHECK(d.as_spans().second.empty());
  }

  CHECK_EQ(tracker::constructions, tracker::destructions);
  return metl_test::exit_code();
}
