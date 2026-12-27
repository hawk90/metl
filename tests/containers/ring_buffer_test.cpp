#include "metl_check.hpp"
#include "test_elements.hpp"

#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <utility>

#include <metl/ring_buffer.hpp>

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

// Every head position with every size, so each place the ring can wrap is seen.
template <std::size_t Capacity>
bool spans_match_everywhere() {
  for (std::size_t head = 0; head < Capacity; ++head) {
    metl::ring_buffer<int, Capacity> ring;
    for (std::size_t i = 0; i < head; ++i) {
      ring.push_back(-1);
      ring.pop_front();
    }
    for (std::size_t size = 0;; ++size) {
      const metl::ring_buffer<int, Capacity>& read_only = ring;
      if (!spans_match(ring) || !spans_match(read_only)) {
        return false;
      }
      const std::size_t room = Capacity - head;
      if (ring.as_spans().first.size() != (size < room ? size : room)) {
        return false;
      }
      if (size == Capacity) {
        break;
      }
      ring.push_back(static_cast<int>(size));
    }
  }
  return true;
}

static_assert(std::is_same_v<decltype(std::declval<metl::ring_buffer<int, 4>&>().as_spans()),
                             std::pair<metl::span<int>, metl::span<int>>>,
              "a mutable ring gives writable spans");
static_assert(std::is_same_v<decltype(std::declval<const metl::ring_buffer<int, 4>&>().as_spans()),
                             std::pair<metl::span<const int>, metl::span<const int>>>,
              "a const ring gives read-only spans");

using metl_test::tracker;

// A ring that has wrapped and is not full: head_ is not slot 0, so a copy or
// move that walked the storage in physical order instead of from the front
// would come out rotated (#755).
using wrapped_ring = metl::ring_buffer<int, 4>;

wrapped_ring make_wrapped() {
  wrapped_ring r;
  for (int v : {0, 0, 1, 2}) {
    r.push_back(v);
  }
  r.pop_front();
  r.pop_front();
  r.push_back(3);  // logical 1 2 3, stored in slots 2 3 0
  return r;
}

bool holds_1_2_3(const wrapped_ring& r) {
  return r.size() == 3 && r[0] == 1 && r[1] == 2 && r[2] == 3;
}

void copies_and_moves_keep_logical_order() {
  const wrapped_ring source = make_wrapped();
  CHECK(holds_1_2_3(source));
  const wrapped_ring copied(source);
  CHECK(holds_1_2_3(copied));
  wrapped_ring copy_assigned;
  copy_assigned = source;
  CHECK(holds_1_2_3(copy_assigned));
  wrapped_ring moved_from = make_wrapped();
  const wrapped_ring moved(static_cast<wrapped_ring&&>(moved_from));
  CHECK(holds_1_2_3(moved));
  wrapped_ring move_source = make_wrapped();
  wrapped_ring move_assigned;
  move_assigned = static_cast<wrapped_ring&&>(move_source);
  CHECK(holds_1_2_3(move_assigned));
}

}  // namespace

int main() {
  copies_and_moves_keep_logical_order();

  metl::ring_buffer<int, 3> buffer;
  CHECK(buffer.empty());
  CHECK_EQ(buffer.capacity(), 3u);

  CHECK(buffer.try_push_back(1));
  CHECK(buffer.try_emplace_back(2));
  CHECK(buffer.try_push_back(3));

  if (CHECK(buffer.full())) {
    CHECK_EQ(buffer.front(), 1);
    CHECK_EQ(buffer.back(), 3);
    CHECK_EQ(buffer[1], 2);
    CHECK_EQ(buffer.at(1), 2);
  }

  CHECK(!buffer.try_push_back(4));

  buffer.pop_front();
  if (CHECK_EQ(buffer.size(), 2u)) {
    CHECK_EQ(buffer.front(), 2);
  }

  buffer.push_overwrite(4);
  if (CHECK_EQ(buffer.size(), 3u)) {
    CHECK_EQ(buffer.front(), 2);
    CHECK_EQ(buffer.back(), 4);
  }

  buffer.push_overwrite(5);
  CHECK_EQ(buffer.front(), 3);
  CHECK_EQ(buffer[1], 4);
  CHECK_EQ(buffer.back(), 5);

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::ring_buffer<tracker, 2> tracked;
    tracked.emplace_back(10);
    tracked.push_overwrite(20);
    tracked.push_overwrite(30);

    if (CHECK_EQ(tracked.size(), 2u)) {
      CHECK_EQ(tracked.front().value, 20);
      CHECK_EQ(tracked.back().value, 30);
    }

    tracked.clear();
  }
  CHECK_EQ(tracker::constructions, tracker::destructions);

  // ---- iteration ------------------------------------------------------------
  // Logical order, including across the wrap. A raw pointer walk over the
  // storage array would go wrong exactly here, which is why the iterator holds
  // a logical index and goes through the same physical_index mapping as at().
  {
    metl::ring_buffer<int, 4> r;
    for (int i = 1; i <= 4; ++i) {
      CHECK(r.try_push_back(i));
    }
    r.pop_front();
    // head is now mid-array: logical order is 2,3,4,5
    CHECK(r.try_push_back(5));

    int walked = 0;
    for (int value : r) {
      walked = walked * 10 + value;
    }
    CHECK_EQ(walked, 2345);

    // Reverse, const, and the cbegin/cend spellings.
    int reversed = 0;
    for (auto it = r.rbegin(); it != r.rend(); ++it) {
      reversed = reversed * 10 + *it;
    }
    CHECK_EQ(reversed, 5432);

    const metl::ring_buffer<int, 4>& cr = r;
    int const_sum = 0;
    for (int value : cr) {
      const_sum += value;
    }
    CHECK_EQ(const_sum, 14);
    CHECK_EQ(static_cast<int>(r.cend() - r.cbegin()), 4);
    CHECK_EQ(cr.front(), 2);
    CHECK_EQ(cr.back(), 5);

    // Random access: the category is claimed, so the operations must work.
    auto it = r.begin();
    CHECK_EQ(*(it + 3), 5);
    CHECK_EQ(it[1], 3);
    it += 2;
    CHECK_EQ(*it, 4);
    CHECK_EQ((it - r.begin()), 2);
    --it;
    CHECK_EQ(*it, 3);
    CHECK(r.begin() < it);
    CHECK(it <= it);

    // A mutable iterator converts to a const one; the reverse must not compile.
    metl::ring_buffer<int, 4>::const_iterator converted = r.begin();
    CHECK_EQ(*converted, 2);
    static_assert(!std::is_convertible<metl::ring_buffer<int, 4>::const_iterator,
                                       metl::ring_buffer<int, 4>::iterator>::value,
                  "const_iterator must not convert back to iterator");

    // Writing through the iterator reaches the element.
    *r.begin() = 20;
    CHECK_EQ(r.front(), 20);
  }

  // ---- ordering between equal iterators (#776) -------------------------------
  {
    metl::ring_buffer<int, 4> r;
    for (int v = 1; v <= 3; ++v) {
      r.push_back(v);
    }
    const auto a = r.begin() + 1;
    const auto b = r.end() - 2;
    CHECK(!(a < b));
    CHECK(!(a > b));
    CHECK(a <= b);
    CHECK(a >= b);
  }

  // ---- iterators of two rings never compare equal --------------------------
  // Same contents, so the logical indices match; only the container differs.
  {
    metl::ring_buffer<int, 4> a;
    metl::ring_buffer<int, 4> b;
    for (int v = 1; v <= 3; ++v) {
      a.push_back(v);
      b.push_back(v);
    }
    CHECK(a.begin() == a.begin());
    CHECK(!(a.begin() == b.begin()));
    CHECK(!(a.end() == b.end()));
    CHECK(!(a.cbegin() == b.cbegin()));
    CHECK(a.begin() != b.begin());
  }

  // ---- over-aligned elements after a wrap (#776) ----------------------------
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::ring_buffer<over_aligned, 3> r;
    for (int k = 0; k < 5; ++k) {
      if (r.full()) {
        r.pop_front();
      }
      r.push_back(over_aligned{k, {}});
    }
    for (const over_aligned& e : r) {
      CHECK(on_64(&e));
    }
  }

  // ---- empty range ----------------------------------------------------------
  {
    metl::ring_buffer<int, 4> empty;
    CHECK(empty.begin() == empty.end());
    CHECK(!(empty.cbegin() != empty.cend()));
    int touched = 0;
    for (int value : empty) {
      touched += value;
    }
    CHECK_EQ(touched, 0);
  }

  // ---- as_spans (#823) ------------------------------------------------------
  {
    CHECK(spans_match_everywhere<1>());
    CHECK(spans_match_everywhere<3>());
    CHECK(spans_match_everywhere<4>());
    CHECK(spans_match_everywhere<5>());
    metl::ring_buffer<int, 4> r;
    for (int i = 0; i < 6; ++i) {
      r.push_overwrite(i);  // holds 2 3 | 4 5, wrapped in the middle
    }
    const auto spans = r.as_spans();
    if (CHECK_EQ(spans.first.size(), 2u) && CHECK_EQ(spans.second.size(), 2u)) {
      spans.first[0] = 20;
      spans.second[1] = 50;
      CHECK_EQ(r.front(), 20);
      CHECK_EQ(r.back(), 50);
    }
  }

  return metl_test::exit_code();
}
