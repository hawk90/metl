// A namespace-scope container is constant-initialized at any size (#613).
//
// The containers zero their storage during constant evaluation, so a
// namespace-scope one lands in .bss with no constructor left to run before
// main(). The constant evaluator counts loop iterations: GCC stops at 262144,
// Clang near a million steps, and past that the object silently falls back to
// dynamic initialization (#613). Each object below is just past a limit that
// zeroing one byte or one slot per iteration would hit; `constinit` makes the
// fallback a compile error. C++17 constant-initializes only some of these (see
// constant_init.hpp), so the check is C++20's.

#include "metl_check.hpp"

#include <cstdint>

#include <metl/arena_allocator.hpp>
#include <metl/fixed_deque.hpp>
#include <metl/fixed_function.hpp>
#include <metl/fixed_queue.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/monotonic_buffer.hpp>
#include <metl/object_pool.hpp>
#include <metl/ring_buffer.hpp>
#include <metl/static_unordered_set.hpp>

#if __cplusplus >= 202002L
namespace {
// Past GCC's 262144 iterations as a byte loop.
constinit metl::fixed_vector<unsigned char, 262145> g_bytes;
constinit metl::fixed_deque<unsigned char, 262145> g_deque;
constinit metl::flat_map<std::uint16_t, std::uint16_t, 65537> g_map;
// Past both compilers' limits as a slot loop.
constinit metl::ring_buffer<std::uint32_t, 262145> g_ring;
constinit metl::fixed_queue<std::uint32_t, 262145> g_queue;
constinit metl::object_pool<std::uint32_t, 262145> g_pool;
constinit metl::static_unordered_set<std::uint32_t, 131073> g_set;
// A small raw buffer keeps the byte loop; it must still constant-initialize.
constinit metl::fixed_function<int(), 16> g_function;
// The byte allocators skip the run-time zeroing under C++20 and still clear
// their buffer in one assignment during constant evaluation (#628).
constinit metl::arena_allocator<262145> g_arena;
constinit metl::monotonic_buffer<262145> g_monotonic;
}  // namespace

int main() {
  // Constant-initialized means empty before any code ran.
  CHECK(g_bytes.empty());
  CHECK(g_deque.empty());
  CHECK(g_map.empty());
  CHECK(g_ring.empty());
  CHECK(g_queue.empty());
  CHECK(g_pool.empty());
  CHECK(g_set.empty());
  CHECK(!g_function);
  CHECK_EQ(g_arena.used(), 0u);
  CHECK(g_monotonic.empty());
  return metl_test::exit_code();
}
#else
int main() {
  return 0;
}
#endif
