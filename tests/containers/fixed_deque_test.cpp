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

// Counts copies apart from moves, so an operation that copies where it should
// move shows at run time (#776); `move_only_value` makes the same point at
// compile time and has no default constructor.
int g_copies = 0;
int g_live = 0;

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

struct copy_counted {
  int value;
  copy_counted() noexcept : value(0) { ++g_live; }
  explicit copy_counted(int input) noexcept : value(input) { ++g_live; }
  copy_counted(const copy_counted& other) noexcept : value(other.value) {
    ++g_live;
    ++g_copies;
  }
  copy_counted(copy_counted&& other) noexcept : value(other.value) { ++g_live; }
  copy_counted& operator=(const copy_counted& other) noexcept {
    value = other.value;
    ++g_copies;
    return *this;
  }
  copy_counted& operator=(copy_counted&& other) noexcept {
    value = other.value;
    return *this;
  }
  ~copy_counted() { --g_live; }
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

}  // namespace

int main() {
  metl::fixed_deque<int, 4> deque;
  if (!deque.empty() || deque.capacity() != 4) {
    return 1;
  }

  if (!deque.try_push_back(2) || !deque.try_push_front(1) || !deque.try_push_back(3)) {
    return 2;
  }

  if (deque.size() != 3 || deque.front() != 1 || deque.back() != 3 || deque[1] != 2 || deque.at(1) != 2) {
    return 3;
  }

  deque.push_front(0);
  if (!deque.full() || deque.front() != 0 || deque.back() != 3) {
    return 4;
  }

  if (deque.try_push_back(4)) {
    return 5;
  }

  deque.pop_front();
  deque.pop_back();
  if (deque.size() != 2 || deque.front() != 1 || deque.back() != 2) {
    return 6;
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::fixed_deque<tracker, 3> tracked;
    tracked.emplace_back(10);
    tracked.emplace_front(5);
    tracked.emplace_back(20);

    if (tracked.front().value != 5 || tracked.back().value != 20 || tracked[1].value != 10) {
      return 7;
    }

    tracked.clear();
  }

  // ---- iteration ------------------------------------------------------------
  // fixed_deque can grow at the front, so its logical order is the one that
  // wraps most readily; iteration has to follow it rather than the storage.
  {
    metl::fixed_deque<int, 4> d;
    if (!d.try_push_back(2) || !d.try_push_back(3)) {
      return 9;
    }
    d.emplace_front(1);  // front insertion moves head backwards, wrapping it

    int walked = 0;
    for (int value : d) {
      walked = walked * 10 + value;
    }
    if (walked != 123) {
      return 10;
    }

    int reversed = 0;
    for (auto it = d.rbegin(); it != d.rend(); ++it) {
      reversed = reversed * 10 + *it;
    }
    if (reversed != 321) {
      return 11;
    }

    const metl::fixed_deque<int, 4>& cd = d;
    if (cd.begin() == cd.end() || static_cast<int>(cd.cend() - cd.cbegin()) != 3) {
      return 12;
    }

    // Random access, and a standard algorithm that needs it.
    if (!std::is_sorted(d.begin(), d.end())) {
      return 13;
    }
    if (*std::max_element(d.begin(), d.end()) != 3) {
      return 14;
    }
    if (*(d.end() - 1) != 3 || d.begin()[1] != 2) {
      return 15;
    }

    // Two deques with the same contents: equal indices, different containers.
    metl::fixed_deque<int, 4> twin;
    for (int v = 1; v <= 3; ++v) {
      twin.push_back(v);
    }
    if (d.begin() == twin.begin() || d.end() == twin.end() || d.cbegin() == twin.cbegin() ||
        !(d.begin() != twin.begin())) {
      return 17;
    }

    metl::fixed_deque<int, 4>::const_iterator converted = d.begin();
    if (*converted != 1) {
      return 16;
    }
  }

  // rvalue pushes at either end move (#776), and a move-only element goes through.
  {
    g_copies = 0;
    metl::fixed_deque<copy_counted, 3> d;
    (void)d.push_front(copy_counted(1));
    (void)d.push_back(copy_counted(2));
    (void)d.push_front(copy_counted(0));
    if (g_copies != 0 || g_live != 3 || d.front().value != 0 || d.back().value != 2) {
      return 18;
    }
    metl::fixed_deque<move_only_value, 2> m;
    (void)m.push_front(move_only_value(1));
    (void)m.push_back(move_only_value(2));
    if (m.front().value != 1 || m.back().value != 2) {
      return 19;
    }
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
      if (!on_64(&e)) {
        return 20;
      }
    }
  }

  // as_spans when push_front made the ring wrap (#823).
  {
    metl::fixed_deque<int, 5> d;
    (void)d.push_back(2);
    (void)d.push_back(3);
    if (!spans_match(d) || !d.as_spans().second.empty()) {
      return 21;
    }
    (void)d.push_front(1);
    const auto spans = d.as_spans();
    if (!spans_match(d) || spans.first.size() != 1 || spans.second.size() != 2) {
      return 22;
    }
    d.pop_back();
    d.pop_back();
    if (!spans_match(d) || !d.as_spans().second.empty()) {
      return 23;
    }
  }

  return tracker::constructions == tracker::destructions ? 0 : 8;
}
