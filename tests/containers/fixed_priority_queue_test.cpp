#include "metl/fixed_priority_queue.hpp"

#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <new>
#include <type_traits>
#include <utility>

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

inline bool operator<(const over_aligned& a, const over_aligned& b) noexcept {
  return a.value < b.value;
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

inline bool operator<(const copy_counted& a, const copy_counted& b) noexcept {
  return a.value < b.value;
}
inline bool operator<(const move_only_value& a, const move_only_value& b) noexcept {
  return a.value < b.value;
}

struct tracker {
  static int constructions;
  static int destructions;
  int value;

  explicit tracker(int v = 0) noexcept : value(v) { ++constructions; }
  tracker(const tracker& other) noexcept : value(other.value) { ++constructions; }
  tracker(tracker&& other) noexcept : value(other.value) { ++constructions; }
  tracker& operator=(const tracker&) noexcept = default;
  tracker& operator=(tracker&&) noexcept = default;
  ~tracker() { ++destructions; }
};

int tracker::constructions = 0;
int tracker::destructions = 0;

struct by_value {
  bool operator()(const tracker& lhs, const tracker& rhs) const noexcept { return lhs.value < rhs.value; }
};

/// A comparator that carries state, to prove the explicit-comparator constructor
/// actually stores it rather than default-constructing a fresh one.
struct offset_less {
  int bias = 0;
  bool operator()(int lhs, int rhs) const noexcept { return (lhs % bias) < (rhs % bias); }
};

/// The whole point of the type: the array must satisfy the heap property after
/// every single operation, not just at the end. Checked directly against the
/// storage rather than inferred from pop order, so a broken sift is caught where
/// it happens.
template <typename Queue, typename Compare>
bool heap_ordered(const Queue& queue, Compare comp) {
  const auto slots = queue.as_span();
  for (std::size_t i = 1; i < slots.size(); ++i) {
    const std::size_t parent = (i - 1) / 2;
    // comp(a, b) means "a comes out after b", so a parent must never come after
    // its child.
    if (comp(slots[parent], slots[i])) {
      return false;
    }
  }
  return true;
}

/// A stateful comparator with no member initializer: default-initialized on
/// its own, its member is indeterminate.
struct sign_less {
  int sign;
  bool operator()(int lhs, int rhs) const noexcept { return sign != 0 ? lhs < rhs : lhs > rhs; }
};

// A comparator with state: `max_first == true` orders as a max-heap.
struct direction {
  bool max_first = true;
  bool operator()(int a, int b) const noexcept { return max_first ? a < b : a > b; }
};

}  // namespace

int main() {
  // ---------------------------------------------------------------------
  // #574: a default-initialized queue value-initializes its comparator, as
  // flat_map and flat_set do. Built over 0xff bytes, an uninitialized `sign`
  // read as non-zero and turned the min-heap into a max-heap.
  // ---------------------------------------------------------------------
  {
    using queue_type = metl::fixed_priority_queue<int, 4, sign_less>;
    alignas(queue_type) static unsigned char bytes[sizeof(queue_type)];
    for (unsigned char& byte : bytes) {
      byte = 0xff;
    }
    auto* queue = ::new (static_cast<void*>(bytes)) queue_type;  // default-initialization
    CHECK(queue->try_push(1));
    CHECK(queue->try_push(2));
    CHECK_EQ(queue->top(), 1);
    queue->~queue_type();
  }

  // ---------------------------------------------------------------------
  // Max-heap by default, and the heap property holds after every push.
  // ---------------------------------------------------------------------
  {
    metl::fixed_priority_queue<int, 8> queue;
    CHECK(queue.empty());
    CHECK(!queue.full());
    CHECK_EQ(queue.size(), 0u);
    CHECK_EQ(queue.capacity(), 8u);

    const int input[] = {5, 1, 8, 3, 8, 0, 7, 2};
    for (int value : input) {
      CHECK(queue.try_push(value));
      CHECK(heap_ordered(queue, std::less<int>{}));
    }
    CHECK(queue.full());
    CHECK_EQ(queue.size(), 8u);
    CHECK_EQ(queue.top(), 8);

    // Pop order is descending, and the invariant survives every pop.
    int previous = 9;
    std::size_t popped = 0;
    while (!queue.empty()) {
      const int current = queue.top();
      CHECK(current <= previous);
      previous = current;
      queue.pop();
      ++popped;
      CHECK(heap_ordered(queue, std::less<int>{}));
    }
    CHECK_EQ(popped, 8u);
    CHECK(queue.empty());
  }

  // ---------------------------------------------------------------------
  // A full queue refuses, and refusing leaves the contents alone.
  // ---------------------------------------------------------------------
  {
    metl::fixed_priority_queue<int, 3> queue;
    CHECK(queue.try_push(1));
    CHECK(queue.try_push(2));
    CHECK(queue.try_push(3));
    CHECK(queue.full());

    // Even a value that would become the new top must be refused.
    CHECK(!queue.try_push(99));
    CHECK_EQ(queue.size(), 3u);
    CHECK_EQ(queue.top(), 3);
    CHECK(!queue.try_emplace(99));
    CHECK_EQ(queue.size(), 3u);
    CHECK_EQ(queue.top(), 3);
  }

  // ---------------------------------------------------------------------
  // std::greater turns it into the min-heap a deadline queue needs.
  // ---------------------------------------------------------------------
  {
    metl::fixed_priority_queue<int, 8, std::greater<int>> queue;
    const int input[] = {5, 1, 8, 3};
    for (int value : input) {
      queue.push(value);
      CHECK(heap_ordered(queue, std::greater<int>{}));
    }
    CHECK_EQ(queue.top(), 1);
    queue.pop();
    CHECK_EQ(queue.top(), 3);
    queue.pop();
    CHECK_EQ(queue.top(), 5);
  }

  // ---------------------------------------------------------------------
  // A stateful comparator is stored, not default-constructed.
  // ---------------------------------------------------------------------
  {
    metl::fixed_priority_queue<int, 8, offset_less> queue{offset_less{10}};
    queue.push(23);  // 23 % 10 == 3
    queue.push(47);  // 47 % 10 == 7
    queue.push(11);  // 11 % 10 == 1
    // A default-constructed offset_less would have bias 0 and divide by zero, so
    // reaching here at all already proves the stored one is in use.
    CHECK_EQ(queue.top(), 47);
  }

  // ---------------------------------------------------------------------
  // erase_if removes the matching elements and restores the heap.
  // ---------------------------------------------------------------------
  {
    metl::fixed_priority_queue<int, 16> queue;
    for (int i = 0; i < 12; ++i) {
      queue.push(i);
    }
    CHECK_EQ(queue.size(), 12u);
    CHECK_EQ(queue.top(), 11);

    // Drop the odd values, including the current top.
    const std::size_t removed = queue.erase_if([](const int& v) { return (v % 2) != 0; });
    CHECK_EQ(removed, 6u);
    CHECK_EQ(queue.size(), 6u);
    CHECK(heap_ordered(queue, std::less<int>{}));
    CHECK_EQ(queue.top(), 10);

    int previous = 99;
    while (!queue.empty()) {
      CHECK(queue.top() <= previous);
      CHECK_EQ(queue.top() % 2, 0);
      previous = queue.top();
      queue.pop();
      CHECK(heap_ordered(queue, std::less<int>{}));
    }

    // Matching nothing, and matching everything.
    for (int i = 0; i < 5; ++i) {
      queue.push(i);
    }
    CHECK_EQ(queue.erase_if([](const int&) { return false; }), 0u);
    CHECK_EQ(queue.size(), 5u);
    CHECK_EQ(queue.erase_if([](const int&) { return true; }), 5u);
    CHECK(queue.empty());
    // Erasing from an empty queue is not a special case.
    CHECK_EQ(queue.erase_if([](const int&) { return true; }), 0u);
  }

  // ---------------------------------------------------------------------
  // Element lifetimes balance across pushes, pops, erase_if and clear.
  // ---------------------------------------------------------------------
  tracker::constructions = 0;
  tracker::destructions = 0;
  {
    metl::fixed_priority_queue<tracker, 8, by_value> queue;
    for (int i = 0; i < 8; ++i) {
      queue.emplace((i * 7) % 8);
      CHECK(heap_ordered(queue, by_value{}));
    }
    CHECK(!queue.try_emplace(99));
    CHECK_EQ(queue.top().value, 7);

    queue.pop();
    queue.pop();
    CHECK_EQ(queue.size(), 6u);
    CHECK_EQ(queue.erase_if([](const tracker& t) { return t.value < 3; }), 3u);
    CHECK(heap_ordered(queue, by_value{}));
    queue.clear();
    CHECK(queue.empty());
  }
  CHECK_EQ(tracker::constructions, tracker::destructions);

  // ---------------------------------------------------------------------
  // Contract details that are compile-time facts, not runtime ones.
  // ---------------------------------------------------------------------
  {
    using queue_type = metl::fixed_priority_queue<int, 4>;
    queue_type queue;
    // top() hands out a const reference even on a mutable queue: a caller must
    // not be able to change the key the heap is ordered by.
    static_assert(std::is_const_v<std::remove_reference_t<decltype(queue.top())>>,
                  "top() must be const-qualified so the ordering key cannot be mutated in place");
    static_assert(std::is_same_v<queue_type::value_type, int>, "value_type");
    static_assert(std::is_same_v<queue_type::value_compare, std::less<int>>, "default comparator");
    // Capacity is a compile-time constant, which is what makes the progress
    // guarantee a compile-time bound.
    CHECK_EQ(queue.capacity(), 4u);
    CHECK(queue.empty());
  }

  // ---------------------------------------------------------------------
  // A single element is the boundary case for both sift directions.
  // ---------------------------------------------------------------------
  {
    metl::fixed_priority_queue<int, 1> queue;
    CHECK(queue.try_push(42));
    CHECK(queue.full());
    CHECK(!queue.try_push(43));
    CHECK_EQ(queue.top(), 42);
    queue.pop();
    CHECK(queue.empty());
    CHECK(heap_ordered(queue, std::less<int>{}));
  }

  // swap exchanges the comparators with the elements, as CHOOSING.md says:
  // each queue keeps popping in the order its elements were heaped by (#755).
  {
    metl::fixed_priority_queue<int, 4, direction> max_queue(direction{true});
    metl::fixed_priority_queue<int, 4, direction> min_queue(direction{false});
    for (int v : {2, 9, 5}) {
      max_queue.push(v);
      min_queue.push(v);
    }
    max_queue.swap(min_queue);
    CHECK_EQ(max_queue.top(), 2);  // now holds the min-heap and its comparator
    CHECK_EQ(min_queue.top(), 9);
    max_queue.push(1);
    min_queue.push(10);
    CHECK_EQ(max_queue.top(), 1);
    CHECK_EQ(min_queue.top(), 10);
    max_queue.pop();
    min_queue.pop();
    CHECK_EQ(max_queue.top(), 2);
    CHECK_EQ(min_queue.top(), 9);
  }

  // Push and pop sift by moves only (#776), also with a move-only element that
  // has no default constructor.
  {
    g_copies = 0;
    metl::fixed_priority_queue<copy_counted, 8> q;
    const int keys[] = {3, 1, 4, 1, 5, 9, 2, 6};
    for (int k : keys) {
      q.push(copy_counted(k));
    }
    q.pop();
    q.pop();
    CHECK_EQ(q.top().value, 5);
    CHECK_EQ(g_copies, 0);
    CHECK_EQ(g_live, 6);
  }
  CHECK_EQ(g_live, 0);
  {
    metl::fixed_priority_queue<move_only_value, 4> q;
    const int keys[] = {2, 7, 1, 8};
    for (int k : keys) {
      q.push(move_only_value(k));
    }
    CHECK_EQ(q.top().value, 8);
    q.pop();
    CHECK_EQ(q.top().value, 7);
  }

  // Over-aligned elements start on their alignment after the heap moves them.
  {
    // Static: 64-byte slots would crowd the 4 KiB QEMU stack.
    static metl::fixed_priority_queue<over_aligned, 4> q;
    const int keys[] = {3, 1, 4};
    for (int k : keys) {
      q.push(over_aligned{k, {}});
    }
    CHECK(on_64(&q.top()));
    q.pop();
    CHECK(on_64(&q.top()));
    CHECK_EQ(q.top().value, 3);
  }

  return metl_test::exit_code();
}
