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

struct tracker {
  static int constructions;
  static int destructions;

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

int tracker::constructions = 0;
int tracker::destructions = 0;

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

int copies_and_moves_keep_logical_order() {
  const wrapped_ring source = make_wrapped();
  if (!holds_1_2_3(source)) {
    return 1;
  }
  const wrapped_ring copied(source);
  if (!holds_1_2_3(copied)) {
    return 2;
  }
  wrapped_ring copy_assigned;
  copy_assigned = source;
  if (!holds_1_2_3(copy_assigned)) {
    return 3;
  }
  wrapped_ring moved_from = make_wrapped();
  const wrapped_ring moved(static_cast<wrapped_ring&&>(moved_from));
  if (!holds_1_2_3(moved)) {
    return 4;
  }
  wrapped_ring move_source = make_wrapped();
  wrapped_ring move_assigned;
  move_assigned = static_cast<wrapped_ring&&>(move_source);
  if (!holds_1_2_3(move_assigned)) {
    return 5;
  }
  return 0;
}

}  // namespace

int main() {
  if (const int failed = copies_and_moves_keep_logical_order(); failed != 0) {
    return 30 + failed;
  }

  metl::ring_buffer<int, 3> buffer;
  if (!buffer.empty() || buffer.capacity() != 3) {
    return 1;
  }

  if (!buffer.try_push_back(1) || !buffer.try_emplace_back(2) || !buffer.try_push_back(3)) {
    return 2;
  }

  if (!buffer.full() || buffer.front() != 1 || buffer.back() != 3 || buffer[1] != 2 || buffer.at(1) != 2) {
    return 3;
  }

  if (buffer.try_push_back(4)) {
    return 4;
  }

  buffer.pop_front();
  if (buffer.size() != 2 || buffer.front() != 2) {
    return 5;
  }

  buffer.push_overwrite(4);
  if (buffer.size() != 3 || buffer.front() != 2 || buffer.back() != 4) {
    return 6;
  }

  buffer.push_overwrite(5);
  if (buffer.front() != 3 || buffer[1] != 4 || buffer.back() != 5) {
    return 7;
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::ring_buffer<tracker, 2> tracked;
    tracked.emplace_back(10);
    tracked.push_overwrite(20);
    tracked.push_overwrite(30);

    if (tracked.size() != 2 || tracked.front().value != 20 || tracked.back().value != 30) {
      return 8;
    }

    tracked.clear();
  }

  // ---- iteration ------------------------------------------------------------
  // Logical order, including across the wrap. A raw pointer walk over the
  // storage array would go wrong exactly here, which is why the iterator holds
  // a logical index and goes through the same physical_index mapping as at().
  {
    metl::ring_buffer<int, 4> r;
    for (int i = 1; i <= 4; ++i) {
      if (!r.try_push_back(i)) {
        return 10;
      }
    }
    r.pop_front();
    if (!r.try_push_back(5)) {  // head is now mid-array: logical order is 2,3,4,5
      return 11;
    }

    int walked = 0;
    for (int value : r) {
      walked = walked * 10 + value;
    }
    if (walked != 2345) {
      return 12;
    }

    // Reverse, const, and the cbegin/cend spellings.
    int reversed = 0;
    for (auto it = r.rbegin(); it != r.rend(); ++it) {
      reversed = reversed * 10 + *it;
    }
    if (reversed != 5432) {
      return 13;
    }

    const metl::ring_buffer<int, 4>& cr = r;
    int const_sum = 0;
    for (int value : cr) {
      const_sum += value;
    }
    if (const_sum != 14) {
      return 14;
    }
    if (static_cast<int>(r.cend() - r.cbegin()) != 4) {
      return 15;
    }
    if (cr.front() != 2 || cr.back() != 5) {
      return 23;
    }

    // Random access: the category is claimed, so the operations must work.
    auto it = r.begin();
    if (*(it + 3) != 5 || it[1] != 3) {
      return 16;
    }
    it += 2;
    if (*it != 4 || (it - r.begin()) != 2) {
      return 17;
    }
    --it;
    if (*it != 3 || !(r.begin() < it) || !(it <= it)) {
      return 18;
    }

    // A mutable iterator converts to a const one; the reverse must not compile.
    metl::ring_buffer<int, 4>::const_iterator converted = r.begin();
    if (*converted != 2) {
      return 19;
    }
    static_assert(!std::is_convertible<metl::ring_buffer<int, 4>::const_iterator,
                                       metl::ring_buffer<int, 4>::iterator>::value,
                  "const_iterator must not convert back to iterator");

    // Writing through the iterator reaches the element.
    *r.begin() = 20;
    if (r.front() != 20) {
      return 20;
    }
  }

  // ---- ordering between equal iterators (#776) -------------------------------
  {
    metl::ring_buffer<int, 4> r;
    for (int v = 1; v <= 3; ++v) {
      r.push_back(v);
    }
    const auto a = r.begin() + 1;
    const auto b = r.end() - 2;
    if (a < b || a > b || !(a <= b) || !(a >= b)) {
      return 25;
    }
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
    if (!(a.begin() == a.begin()) || a.begin() == b.begin() || a.end() == b.end() ||
        a.cbegin() == b.cbegin() || !(a.begin() != b.begin())) {
      return 24;
    }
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
      if (!on_64(&e)) {
        return 26;
      }
    }
  }

  // ---- empty range ----------------------------------------------------------
  {
    metl::ring_buffer<int, 4> empty;
    if (empty.begin() != empty.end() || empty.cbegin() != empty.cend()) {
      return 21;
    }
    int touched = 0;
    for (int value : empty) {
      touched += value;
    }
    if (touched != 0) {
      return 22;
    }
  }

  // ---- as_spans (#823) ------------------------------------------------------
  {
    if (!spans_match_everywhere<1>() || !spans_match_everywhere<3>() || !spans_match_everywhere<4>() ||
        !spans_match_everywhere<5>()) {
      return 27;
    }
    metl::ring_buffer<int, 4> r;
    for (int i = 0; i < 6; ++i) {
      r.push_overwrite(i);  // holds 2 3 | 4 5, wrapped in the middle
    }
    const auto spans = r.as_spans();
    if (spans.first.size() != 2 || spans.second.size() != 2) {
      return 28;
    }
    spans.first[0] = 20;
    spans.second[1] = 50;
    if (r.front() != 20 || r.back() != 50) {
      return 29;
    }
  }

  return tracker::constructions == tracker::destructions ? 0 : 9;
}
