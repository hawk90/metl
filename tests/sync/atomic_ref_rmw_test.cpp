// atomic_ref's read-modify-write operations on a 4-byte T, which every core
// with a lock-free word CAS runs. ARMv6-M has none, so there the operations
// must not compile (#166): on Cortex-M0 the capability gate must reject this
// file (tools/target/run_qemu_tests.py).
// qemu: needs-cas

#include "metl_check.hpp"

#include <atomic>
#include <cstdint>

#include <metl/atomic_ref.hpp>

int main() {
  alignas(metl::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t word = 5;
  const metl::atomic_ref<std::uint32_t> ref(word);

  CHECK_EQ(ref.exchange(7u), 5u);
  CHECK_EQ(ref.fetch_add(3u), 7u);
  CHECK_EQ(ref.fetch_sub(1u), 10u);
  CHECK_EQ(ref.fetch_or(0x10u), 9u);
  CHECK_EQ(ref.fetch_and(0x18u), 0x19u);
  CHECK_EQ(ref.fetch_xor(0x08u), 0x18u);
  CHECK_EQ(word, 0x10u);

  std::uint32_t expected = 0x10u;
  CHECK(ref.compare_exchange_strong(expected, 1u));
  CHECK(!ref.compare_exchange_strong(expected, 2u));
  CHECK_EQ(expected, 1u);
  while (!ref.compare_exchange_weak(expected, 3u, std::memory_order_acq_rel)) {
  }
  CHECK_EQ(ref.load(), 3u);

  return metl_test::exit_code();
}
