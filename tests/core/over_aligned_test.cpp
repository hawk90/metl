// Every METL type that stores a user's T, instantiated with an over-aligned T
// (#784). The element is aligned to 64 and exactly 64 bytes, so it is never
// padded itself; a METL type that puts it next to another member may be.
//
// MSVC reports that padding as C4324 at /W4, inside METL's header, so a
// consumer building with /W4 /WX could not use the type at all. MSVC's own
// standard library turns C4324 off in its headers (_STL_DISABLED_WARNINGS),
// so std::map<int, T> builds where a METL map did not. This file must
// therefore build with no warning disabled: it is the regression test for
// every METL header that wraps a user T, under host-test's MSVC /W4 /WX jobs.
//
// It also runs: every element must start on its 64-byte boundary.
#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <metl/expected.hpp>
#include <metl/fixed_deque.hpp>
#include <metl/fixed_priority_queue.hpp>
#include <metl/fixed_queue.hpp>
#include <metl/fixed_stack.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/handle_pool.hpp>
#include <metl/lookup_table.hpp>
#include <metl/mpmc_queue.hpp>
#include <metl/object_pool.hpp>
#include <metl/optional.hpp>
#include <metl/ring_buffer.hpp>
#include <metl/spsc_queue.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

struct alignas(64) wide {
  int value;
  unsigned char pad[60];
};
static_assert(sizeof(wide) == 64 && alignof(wide) == 64, "wide is never padded itself");

inline bool operator<(const wide& a, const wide& b) noexcept {
  return a.value < b.value;
}
inline bool operator==(const wide& a, const wide& b) noexcept {
  return a.value == b.value;
}

struct wide_hash {
  std::size_t operator()(const wide& w) const noexcept { return static_cast<std::size_t>(w.value); }
};

// The same, with a destructor: optional and expected store it in their
// non-trivial unions, a different definition from the trivial one.
struct alignas(64) owned {
  int value;
  unsigned char pad[60];
  explicit owned(int v) noexcept : value(v), pad{} {}
  owned(const owned& other) noexcept : value(other.value), pad{} {}
  owned& operator=(const owned& other) noexcept {
    value = other.value;
    return *this;
  }
  ~owned() { value = -1; }
};
static_assert(sizeof(owned) == 64 && !std::is_trivially_destructible_v<owned>, "owned has a destructor");

bool on_64(const void* p) {
  return reinterpret_cast<std::uintptr_t>(p) % 64 == 0;
}

wide make(int v) {
  return wide{v, {}};
}

// Static, not on the stack: 64-byte slots would crowd the 4 KiB QEMU stack.
void sequences() {
  static metl::fixed_vector<wide, 2> vector;
  (void)vector.emplace_back(make(1));
  CHECK(on_64(&vector[0]));

  static metl::fixed_deque<wide, 2> deque;
  (void)deque.push_back(make(1));
  CHECK(on_64(&deque.front()));

  static metl::ring_buffer<wide, 2> ring;
  ring.push_back(make(1));
  CHECK(on_64(&ring.front()));

  static metl::fixed_queue<wide, 2> queue;
  (void)queue.push(make(1));
  CHECK(on_64(&queue.front()));

  static metl::fixed_stack<wide, 2> stack;
  (void)stack.push(make(1));
  CHECK(on_64(&stack.top()));

  static metl::fixed_priority_queue<wide, 2> heap;
  heap.push(make(1));
  CHECK(on_64(&heap.top()));
}

void associative() {
  static metl::flat_map<int, wide, 2> flat_map;
  CHECK(flat_map.try_emplace(1, make(1)).second);
  CHECK(on_64(flat_map.find_value(1)));

  static metl::flat_set<wide, 2> flat_set;
  CHECK(flat_set.try_emplace(make(1)).second);
  CHECK(on_64(&*flat_set.begin()));

  static metl::static_unordered_map<int, wide, 2> map;
  CHECK(map.try_emplace(1, make(1)).second);
  CHECK(on_64(map.find_value(1)));

  static metl::static_unordered_set<wide, 2, wide_hash> set;
  CHECK(set.try_emplace(make(1)).second);
  CHECK(on_64(&*set.begin()));

  using table_type = metl::lookup_table<int, wide, 1>;
  static const table_type table(std::array<table_type::value_type, 1>{{{1, make(1)}}});
  CHECK(on_64(table.find_value(1)));
}

void vocabulary() {
  static metl::optional<wide> optional;
  optional.emplace(make(1));
  CHECK(on_64(&*optional));

  static metl::expected<wide, int> value(metl::in_place, make(1));
  CHECK(on_64(&*value));

  static metl::expected<int, wide> error(metl::unexpect, make(1));
  CHECK(on_64(&error.error()));

  static metl::expected<void, wide> void_error(metl::unexpect, make(1));
  CHECK(on_64(&void_error.error()));

  static metl::optional<owned> owned_optional;
  owned_optional.emplace(1);
  CHECK(on_64(&*owned_optional));

  static metl::expected<owned, int> owned_value(metl::in_place, 1);
  CHECK(on_64(&*owned_value));

  static metl::expected<int, owned> owned_error(metl::unexpect, 1);
  CHECK(on_64(&owned_error.error()));

  static metl::expected<void, owned> owned_void_error(metl::unexpect, 1);
  CHECK(on_64(&owned_void_error.error()));
}

void memory() {
  static metl::object_pool<wide, 2> objects;
  wide* object = objects.try_emplace(make(1));
  CHECK(object != nullptr && on_64(object));

  static metl::handle_pool<wide, 2> handles;
  const auto handle = handles.try_emplace(make(1));
  CHECK(handles.get(handle) != nullptr && on_64(handles.get(handle)));

  // arena_allocator refuses a T aligned past std::max_align_t by static_assert.
}

void queues() {
  static metl::spsc_queue<wide, 2> spsc;
  CHECK(spsc.try_push(make(1)));
  static wide out{};
  CHECK(spsc.try_pop(out) && out.value == 1);

  // ARMv6-M has no compare-exchange, so mpmc_queue refuses to instantiate
  // there (as layout_probe.cpp guards it); every other type still runs.
#if !defined(__ARM_ARCH_6M__)
  static metl::mpmc_queue<wide, 2> mpmc;
  CHECK(mpmc.try_push(make(2)));
  CHECK(mpmc.try_pop(out) && out.value == 2);
#endif
}

// Aligned past the cache line, so stricter than what the queues ask for on
// their own (#792): alignas(METL_CACHELINE_SIZE) on such a slot is ill-formed,
// and Clang rejects it. 64 is not enough to show that where a line is 128.
struct alignas(2 * METL_CACHELINE_SIZE) past_line {
  int value;
  unsigned char pad[2 * METL_CACHELINE_SIZE - sizeof(int)];
};
static_assert(alignof(metl::spsc_queue<past_line, 2>) == alignof(past_line), "the queue is aligned for T");
static_assert(alignof(metl::spsc_queue<int, 2>) == METL_CACHELINE_SIZE, "a small T keeps the cache line");

void queues_past_the_line() {
  static metl::spsc_queue<past_line, 2> spsc;
  CHECK(spsc.try_push(past_line{1, {}}));
  static past_line out{};
  CHECK(spsc.try_pop(out) && out.value == 1);

#if !defined(__ARM_ARCH_6M__)
  static_assert(alignof(metl::mpmc_queue<past_line, 2>) == alignof(past_line), "the queue is aligned for T");
  static_assert(alignof(metl::mpmc_queue<int, 2>) == METL_CACHELINE_SIZE, "a small T keeps the cache line");
  static metl::mpmc_queue<past_line, 2> mpmc;
  CHECK(mpmc.try_push(past_line{2, {}}));
  CHECK(mpmc.try_pop(out) && out.value == 2);
#endif
}

}  // namespace

int main() {
  sequences();
  associative();
  vocabulary();
  memory();
  queues();
  queues_past_the_line();
  return metl_test::exit_code();
}
