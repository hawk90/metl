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

}  // namespace

int main() {
  metl::monotonic_buffer<32> buffer;
  if (!buffer.empty() || buffer.capacity() != 32 || buffer.used() != 0) {
    return 1;
  }

  void* raw = buffer.try_allocate(3, 1);
  if (raw == nullptr || buffer.used() != 3 || buffer.remaining() != 29) {
    return 2;
  }

  aligned_value* aligned = buffer.try_emplace<aligned_value>(1u, 2u);
  if (aligned == nullptr || (reinterpret_cast<std::uintptr_t>(aligned) % alignof(aligned_value)) != 0u) {
    return 3;
  }

  pair_value* pair = buffer.try_emplace<pair_value>(4, 5);
  if (pair == nullptr || pair->lhs != 4 || pair->rhs != 5) {
    return 4;
  }

  const std::size_t used_before_fail = buffer.used();
  if (buffer.try_allocate(128, 1) != nullptr || buffer.used() != used_before_fail) {
    return 5;
  }

  buffer.reset();
  if (!buffer.empty() || buffer.used() != 0 || buffer.remaining() != 32) {
    return 6;
  }

  pair_value* reused = buffer.try_emplace<pair_value>(7, 8);
  if (reused == nullptr || reused->lhs != 7 || reused->rhs != 8) {
    return 7;
  }

  // The last byte can be handed out, and nothing after it: a request that
  // fills the buffer exactly succeeds, one more byte does not (#755).
  {
    metl::monotonic_buffer<32> exact;
    if (exact.try_allocate(32, 1) == nullptr || exact.used() != 32) {
      return 20;
    }
    if (exact.try_allocate(1, 1) != nullptr || exact.used() != 32) {
      return 21;
    }
  }

  return 0;
}
