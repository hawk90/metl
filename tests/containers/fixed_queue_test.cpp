#include <cstdint>

#include <metl/fixed_queue.hpp>

namespace {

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
  metl::fixed_queue<int, 3> queue;
  if (!queue.empty() || queue.capacity() != 3) {
    return 1;
  }

  if (!queue.try_push(1) || !queue.try_emplace(2) || !queue.try_push(3)) {
    return 2;
  }

  if (!queue.full() || queue.front() != 1 || queue.back() != 3) {
    return 3;
  }

  if (queue.try_push(4)) {
    return 4;
  }

  queue.pop();
  if (queue.size() != 2 || queue.front() != 2) {
    return 5;
  }

  queue.push(4);
  if (queue.back() != 4 || queue.front() != 2) {
    return 6;
  }

  queue.clear();
  if (!queue.empty()) {
    return 7;
  }

  tracker::constructions = 0;
  tracker::destructions = 0;

  {
    metl::fixed_queue<tracker, 2> tracked;
    tracked.emplace(10);
    tracked.push(tracker(20));

    if (tracked.front().value != 10 || tracked.back().value != 20) {
      return 8;
    }

    tracked.pop();
    if (tracked.front().value != 20) {
      return 9;
    }
  }

  // An rvalue push moves (#776), across a wrap at capacity 2, and a move-only
  // element goes through.
  {
    g_copies = 0;
    metl::fixed_queue<copy_counted, 2> q;
    for (int k = 0; k < 5; ++k) {
      (void)q.push(copy_counted(k));
      if (q.front().value != k) {
        return 11;
      }
      q.pop();
    }
    if (g_copies != 0 || g_live != 0 || !q.empty()) {
      return 12;
    }
    metl::fixed_queue<move_only_value, 2> m;
    (void)m.push(move_only_value(1));
    (void)m.push(move_only_value(2));
    m.pop();
    if (m.front().value != 2) {
      return 13;
    }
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
    if (!on_64(&q.front()) || !on_64(&q.back())) {
      return 14;
    }
    metl::fixed_queue<int, 1> one;
    for (int k = 0; k < 3; ++k) {
      if (!one.try_push(k) || one.try_push(k) || one.front() != k) {
        return 15;
      }
      one.pop();
    }
    if (!one.empty()) {
      return 16;
    }
  }

  return tracker::constructions == tracker::destructions ? 0 : 10;
}
