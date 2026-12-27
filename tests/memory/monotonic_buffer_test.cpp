#include "metl_check.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <metl/monotonic_buffer.hpp>

namespace {

struct alignas(8) aligned_value {
  aligned_value(std::uint32_t a, std::uint32_t b) : first(a), second(b) {}

  std::uint32_t first;
  std::uint32_t second;
};

struct pair_value {
  pair_value(int a, int b) : lhs(a), rhs(b) {}

  int lhs;
  int rhs;
};

// Not copyable or movable (#165): a copy duplicated the bytes while every
// pointer already handed out still pointed into the source.
template <std::size_t Capacity>
constexpr bool pinned_v = !std::is_copy_constructible_v<metl::monotonic_buffer<Capacity>> &&
                          !std::is_move_constructible_v<metl::monotonic_buffer<Capacity>> &&
                          !std::is_copy_assignable_v<metl::monotonic_buffer<Capacity>> &&
                          !std::is_move_assignable_v<metl::monotonic_buffer<Capacity>>;
static_assert(pinned_v<32>, "monotonic_buffer must not be copyable or movable");
static_assert(pinned_v<0>, "monotonic_buffer<0> keeps the general buffer's interface");

#if !METL_NO_EXCEPTIONS
struct throws_on_build {
  explicit throws_on_build(int) { throw 1; }
  int payload[4];
};
#endif

}  // namespace

int main() {
  metl::monotonic_buffer<32> buffer;
  CHECK(buffer.empty());
  CHECK_EQ(buffer.capacity(), 32u);
  CHECK_EQ(buffer.used(), 0u);

  void* raw = buffer.try_allocate(3, 1);
  CHECK(raw != nullptr);
  CHECK_EQ(buffer.used(), 3u);
  CHECK_EQ(buffer.remaining(), 29u);

  aligned_value* aligned = buffer.try_emplace<aligned_value>(1u, 2u);
  if (CHECK(aligned != nullptr)) {
    CHECK_EQ((reinterpret_cast<std::uintptr_t>(aligned) % alignof(aligned_value)), 0u);
  }

  pair_value* pair = buffer.try_emplace<pair_value>(4, 5);
  if (CHECK(pair != nullptr)) {
    CHECK_EQ(pair->lhs, 4);
    CHECK_EQ(pair->rhs, 5);
  }

  const std::size_t used_before_fail = buffer.used();
  CHECK(buffer.try_allocate(128, 1) == nullptr);
  CHECK_EQ(buffer.used(), used_before_fail);

  buffer.reset();
  CHECK(buffer.empty());
  CHECK_EQ(buffer.used(), 0u);
  CHECK_EQ(buffer.remaining(), 32u);

  pair_value* reused = buffer.try_emplace<pair_value>(7, 8);
  if (CHECK(reused != nullptr)) {
    CHECK_EQ(reused->lhs, 7);
    CHECK_EQ(reused->rhs, 8);
  }

  // The last byte can be handed out, and nothing after it: a request that
  // fills the buffer exactly succeeds, one more byte does not (#755).
  {
    metl::monotonic_buffer<32> exact;
    CHECK(exact.try_allocate(32, 1) != nullptr);
    CHECK_EQ(exact.used(), 32u);
    CHECK(exact.try_allocate(1, 1) == nullptr);
    CHECK_EQ(exact.used(), 32u);
  }

  // Padding alone can exceed what is left while the bytes would still fit
  // (#770). The storage is aligned to max_align_t, so after one byte reaching
  // that alignment again takes alignof(max_align_t) - 1 bytes of padding, more
  // than the buffer of half that holds.
  {
    constexpr std::size_t align = alignof(std::max_align_t);
    metl::monotonic_buffer<align / 2> small;
    CHECK(small.try_allocate(1, 1) != nullptr);
    CHECK_EQ(small.remaining(), align / 2 - 1);
    CHECK(small.try_allocate(1, align) == nullptr);
    CHECK_EQ(small.used(), 1u);
  }

#if !METL_NO_EXCEPTIONS
  // A throwing constructor propagates, and the bytes it was given stay used
  // until reset, as the header says (#770).
  {
    metl::monotonic_buffer<64> keeps;
    bool threw = false;
    try {
      (void)keeps.try_emplace<throws_on_build>(1);
    } catch (int) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!(keeps.used() < sizeof(throws_on_build)));
    keeps.reset();
    CHECK_EQ(keeps.used(), 0u);
  }
#endif

  return metl_test::exit_code();
}
