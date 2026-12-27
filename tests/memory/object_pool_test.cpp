#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>

#include <metl/object_pool.hpp>

namespace {

struct tracker {
  static int constructions;
  static int destructions;

  tracker() : value(0) { ++constructions; }
  explicit tracker(int input) : value(input) { ++constructions; }
  ~tracker() { ++destructions; }

  int value;
};

int tracker::constructions = 0;
int tracker::destructions = 0;

// Records the value it held when destroyed: a pool that wrote its free-list
// link into the slot before ~T() ran would make it report the link instead.
struct last_words {
  static std::uint32_t heard;

  explicit last_words(std::uint32_t input) : value(input) {}
  ~last_words() { heard = value; }

  std::uint32_t value;
};

std::uint32_t last_words::heard = 0;

// The free-list order: the slot freed last is reused first, and only an
// empty free list takes a slot never used.
void reuse_order() {
  metl::object_pool<int, 3> pool;
  int* a = pool.try_emplace(1);
  if (CHECK(a != nullptr)) {
    CHECK(pool.destroy(a));
    CHECK_EQ(pool.try_emplace(2), a);
  }
  int* b = pool.try_emplace(3);
  int* c = pool.try_emplace(4);
  CHECK(b != nullptr);
  CHECK(c != nullptr);
  CHECK(!(b == a));
  CHECK(!(c == a));
  CHECK(!(c == b));
  CHECK(pool.full());
  CHECK(pool.destroy(a));
  CHECK(pool.destroy(c));
  CHECK_EQ(pool.try_emplace(5), c);
  CHECK_EQ(pool.try_emplace(6), a);
  CHECK(pool.try_emplace(7) == nullptr);
}

void link_after_destructor() {
  metl::object_pool<last_words, 4> pool;
  last_words* first = pool.try_emplace(0xA5A5A5A5u);
  last_words* second = pool.try_emplace(0x5A5A5A5Au);
  CHECK(pool.destroy(first));
  CHECK_EQ(last_words::heard, 0xA5A5A5A5u);
  CHECK(pool.destroy(second));
  CHECK_EQ(last_words::heard, 0x5A5A5A5Au);
}

// A one-byte T: past 255 slots each one widens to hold a 16-bit link. Every
// slot is reachable and distinct on both sides of that boundary.
static_assert(sizeof(metl::object_pool<std::uint8_t, 255>) < 2 * 255, "255 slots still link in one byte");
template <std::size_t Count>
void byte_sized_wide_links() {
  static metl::object_pool<std::uint8_t, Count> pool;
  std::uint8_t* slots[Count] = {};
  for (int round = 0; round < 2; ++round) {
    for (std::size_t i = 0; i < Count; ++i) {
      slots[i] = pool.try_emplace(static_cast<std::uint8_t>(i));
      CHECK(slots[i] != nullptr);
    }
    CHECK(pool.full());
    CHECK(pool.try_emplace(std::uint8_t{0}) == nullptr);
    for (std::size_t i = 0; i < Count; ++i) {
      CHECK_DEREF_EQ(slots[i], static_cast<std::uint8_t>(i));
    }
    for (std::size_t i = 0; i < Count; i += 2) {  // free in two interleaved passes
      CHECK(pool.destroy(slots[i]));
    }
    for (std::size_t i = 1; i < Count; i += 2) {
      CHECK(pool.destroy(slots[i]));
    }
  }
  CHECK(pool.empty());
}

}  // namespace

int main() {
  tracker::constructions = 0;
  tracker::destructions = 0;

  metl::object_pool<tracker, 2> pool;
  CHECK(pool.empty());
  CHECK_EQ(pool.capacity(), 2u);
  CHECK_EQ(pool.available(), 2u);

  tracker* first = pool.try_emplace(10);
  tracker* second = pool.try_emplace(20);
  CHECK(!(first == second));
  if (CHECK(first != nullptr)) {
    CHECK_EQ(first->value, 10);
  }
  if (CHECK(second != nullptr)) {
    CHECK_EQ(second->value, 20);
  }
  CHECK(pool.full());
  CHECK_EQ(pool.size(), 2u);

  CHECK(pool.try_emplace(30) == nullptr);

  CHECK(pool.contains(first));
  CHECK(pool.contains(second));
  CHECK(!pool.contains(nullptr));

  CHECK(pool.destroy(first));
  CHECK(!pool.contains(first));
  CHECK_EQ(pool.available(), 1u);

  tracker* third = pool.try_emplace(30);
  if (CHECK(third != nullptr)) {
    CHECK_EQ(third->value, 30);
  }
  CHECK(pool.full());

  int local = 0;
  CHECK(!pool.destroy(reinterpret_cast<tracker*>(&local)));

  pool.clear();
  CHECK(pool.empty());
  CHECK_EQ(pool.available(), 2u);

  CHECK_EQ(tracker::constructions, tracker::destructions);

  reuse_order();
  link_after_destructor();
  // 255 is the last capacity whose links are one byte, 256 the first with two.
  byte_sized_wide_links<255>();
  byte_sized_wide_links<256>();
  byte_sized_wide_links<300>();
  return metl_test::exit_code();
}
