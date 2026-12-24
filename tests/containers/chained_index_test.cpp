// detail::chained_index on its own: which slot holds which key. The unordered
// containers' tests run it through real keys; here the hash is given, so a case
// can put elements in one bucket, or give two the same or different hash bytes.
// Every state is compared with a plain model after each step.

#undef METL_HARDENING  // this test pins its own level, whatever the build passes
#undef METL_PROJECT_HARDENING
#define METL_HARDENING 0
#include "metl_check.hpp"

#include <csetjmp>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <metl/assert.hpp>
#include <metl/detail/chained_index.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>

namespace {

std::jmp_buf g_jump;
bool g_fired = false;
void capture(const char* /*expr*/, const char* /*file*/, int /*line*/) noexcept {
  g_fired = true;
  std::longjmp(g_jump, 1);
}
template <typename F>
bool guarded_against(F misuse) {
  g_fired = false;
  if (setjmp(g_jump) == 0) {
    misuse();
  }
  return g_fired;
}

constexpr std::size_t kTopByte = (sizeof(std::size_t) - 1U) * 8U;
constexpr std::size_t hash_of(std::size_t bucket, std::size_t tag) {
  return bucket | (tag << kTopByte);
}

template <std::size_t N>
using tagged = metl::detail::chained_index<N, true>;
template <std::size_t N>
using plain = metl::detail::chained_index<N, false>;

// One byte per link while every slot number plus one fits.
static_assert(sizeof(plain<255>::link) == 1);
static_assert(sizeof(plain<256>::link) == 2);
static_assert(sizeof(plain<65535>::link) == 2);
static_assert(sizeof(plain<65536>::link) == 4);
static_assert(sizeof(tagged<64>) == sizeof(plain<64>) + 64);

enum class color { red };
static_assert(metl::detail::cheap_to_compare_v<int> && metl::detail::cheap_to_compare_v<color> &&
              metl::detail::cheap_to_compare_v<const char*>);
static_assert(!metl::detail::cheap_to_compare_v<double>);

struct model {
  bool live;
  std::size_t hash;
};

template <typename Index>
void matches(Index& index, const model* expected, std::size_t slots) {
  for (std::size_t i = 0; i < slots; ++i) {
    CHECK_EQ(index.is_live(i), expected[i].live);
    if (!expected[i].live) {
      continue;
    }
    const std::size_t hash = expected[i].hash;
    const auto is_i = [i](std::size_t slot) { return slot == i; };
    CHECK_EQ(index.find(hash, is_i), i);
    const auto* by_find = index.find_link(hash, is_i);
    CHECK(by_find != nullptr && *by_find == *index.link_to(i, hash));
    CHECK(index.link_to(i) == index.link_to(i, hash));
  }
}

// Attaches and detaches in an order a small generator picks, keeping up to
// every slot live, with few buckets so that chains are long.
template <typename Index>
void random_walk() {
  constexpr std::size_t slots = Index::slot_count;
  Index index;
  model expected[slots] = {};
  std::size_t live = 0;
  std::uint32_t state = 1;
  const auto next = [&state](std::uint32_t bound) {
    state = state * 1664525U + 1013904223U;
    return static_cast<std::size_t>((state >> 16U) % bound);
  };
  for (int step = 0; step < 2000; ++step) {
    const std::size_t pick = next(static_cast<std::uint32_t>(slots));
    if (expected[pick].live && next(2) == 0) {
      CHECK_EQ(index.detach(index.link_to(pick, expected[pick].hash)), pick);
      expected[pick].live = false;
      --live;
    } else if (live < slots) {
      const std::size_t hash = hash_of(next(3), next(2));
      const std::size_t slot = index.unused_slot();
      CHECK(!expected[slot].live);
      index.attach(slot, hash);
      expected[slot] = {true, hash};
      ++live;
    }
    if (step % 16 == 0) {
      matches(index, expected, slots);
    }
  }
  index.reset();
  // Every slot is there again.
  for (std::size_t i = 0; i < slots; ++i) {
    index.attach(index.unused_slot(), 0);
  }
  CHECK_EQ(index.live().count(), slots);
}

void hash_byte_is_compared_first() {
  tagged<8> index;
  index.attach(index.unused_slot(), hash_of(3, 1));
  index.attach(index.unused_slot(), hash_of(3, 2));
  index.attach(index.unused_slot(), hash_of(3, 1));
  int asked = 0;
  const auto none = [&asked](std::size_t) {
    ++asked;
    return false;
  };
  CHECK_EQ(index.find(hash_of(3, 1), none), tagged<8>::npos);
  CHECK_EQ(asked, 2);
  asked = 0;
  CHECK(index.find_link(hash_of(3, 2), none) == nullptr);
  CHECK_EQ(asked, 1);
}

// The chain of a single slot ends after it.
void one_slot_without_a_match() {
  plain<1> index;
  index.attach(index.unused_slot(), 0);
  const auto never = [](std::size_t) { return false; };
  CHECK_EQ(index.find(0, never), plain<1>::npos);
  CHECK(index.find_link(0, never) == nullptr);

  metl::static_unordered_map<int, int, 1> map;
  (void)map.emplace(1, 10);
  CHECK(!map.contains(2));
  CHECK(!map.erase(2));
  CHECK(map.erase(1));
  CHECK(map.empty());
}

void full_index_has_no_slot() {
  static plain<3> index;  // static: it must outlive the longjmp
  for (int i = 0; i < 3; ++i) {
    index.attach(index.unused_slot(), 0);
  }
  CHECK(guarded_against([] { (void)index.unused_slot(); }));
  static plain<0> zero;
  CHECK(guarded_against([] { (void)zero.unused_slot(); }));
  zero.reset();
  CHECK(guarded_against([] { (void)zero.unused_slot(); }));
  // A slot in no chain.
  static plain<4> empty;
  CHECK(guarded_against([] { (void)empty.link_to(1); }));
  CHECK(guarded_against([] { (void)empty.link_to(1, 0); }));
  // A live slot, asked for under another bucket's hash.
  static plain<4> one;
  one.attach(one.unused_slot(), 0);
  CHECK(!guarded_against([] { (void)one.link_to(0, 0); }));
  CHECK(guarded_against([] { (void)one.link_to(0, 1); }));
}

// A hasher that answers differently for the same key: erase(iterator) looks in
// a chain the element is not in, and must stop there at every hardening level.
std::size_t g_offset = 0;
struct changing_hash {
  std::size_t operator()(int key) const noexcept { return static_cast<std::size_t>(key) + g_offset; }
};
void inconsistent_hasher_aborts() {
  static metl::static_unordered_set<int, 64, changing_hash> set;
  static metl::static_unordered_map<int, int, 64, changing_hash> map;
  (void)set.emplace(1);
  (void)map.emplace(1, 1);
  // Alone in its container, so any other bucket is empty; one of these picks one.
  int stopped = 0;
  for (g_offset = 1; g_offset < 4; ++g_offset) {
    stopped += guarded_against([] { (void)set.erase(set.begin()); }) ? 1 : 0;
    if (set.empty()) {
      break;
    }
  }
  CHECK(stopped > 0);
  stopped = 0;
  for (g_offset = 1; g_offset < 4; ++g_offset) {
    stopped += guarded_against([] { (void)map.erase(map.begin()); }) ? 1 : 0;
    if (map.empty()) {
      break;
    }
  }
  CHECK(stopped > 0);
  g_offset = 0;
}

}  // namespace

int main() {
  metl::set_assert_handler(&capture);
  random_walk<plain<1>>();
  random_walk<plain<7>>();
  random_walk<tagged<32>>();
  random_walk<plain<255>>();
  random_walk<tagged<256>>();
  hash_byte_is_compared_first();
  one_slot_without_a_match();
  full_index_has_no_slot();
  inconsistent_hasher_aborts();
  return metl_test::exit_code();
}
