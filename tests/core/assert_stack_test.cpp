// docs/ASSERT_HANDLER.md says: the words at the top of the stack, saved in the
// assert handler, hold the return address of the check that failed. Run it on each
// Cortex-M, where people depend on it when the strings are switched off.

#include "metl_check.hpp"

#if defined(__arm__) && defined(__GNUC__)

#include <csetjmp>
#include <cstddef>
#include <cstdint>

#include <metl/assert.hpp>
#include <metl/fixed_vector.hpp>

// Each of the two functions that fail has a section of its own; the linker defines
// where it starts and stops.
extern "C" {
extern const char __start_read_speed_code[];
extern const char __stop_read_speed_code[];
extern const char __start_read_limit_code[];
extern const char __stop_read_limit_code[];
}

namespace {

constexpr std::size_t kWords = 32;  // as many as the page saves
std::jmp_buf g_jump;
std::uint32_t g_stack[kWords];

// From the linker script: the end of the stack, and often of the RAM.
extern "C" std::uint32_t __stack[];

void save_stack(const char*, const char*, int) noexcept {
  const auto* words = static_cast<const volatile std::uint32_t*>(__builtin_frame_address(0));
  for (std::size_t i = 0; i < kWords && words + i < __stack; ++i) {
    g_stack[i] = words[i];
  }
  std::longjmp(g_jump, 1);
}

metl::fixed_vector<int, 4> g_speeds;
metl::fixed_vector<int, 4> g_limits;
volatile std::size_t g_index = 2;
volatile int g_sink;

__attribute__((noinline, section("read_speed_code"))) void read_speed() {
  g_sink = g_speeds[g_index];
  g_sink = 1;
}

__attribute__((noinline, section("read_limit_code"))) void read_limit() {
  g_sink = g_limits[g_index];
  g_sink = 2;
}

bool on_stack(const char* start, const char* stop) {
  const auto first = reinterpret_cast<std::uintptr_t>(start);
  const auto last = reinterpret_cast<std::uintptr_t>(stop);
  for (const std::uint32_t word : g_stack) {
    // first + 1 is the pointer to the function, which is on the stack because
    // fail_in got it, whether or not a check failed there.
    if ((word & 1u) != 0 && word > first + 1 && word <= last) {
      return true;
    }
  }
  return false;
}

bool speed_on_stack() {
  return on_stack(__start_read_speed_code, __stop_read_speed_code);
}

bool limit_on_stack() {
  return on_stack(__start_read_limit_code, __stop_read_limit_code);
}

void fail_in(void (*function)()) {
  for (std::uint32_t& word : g_stack) {
    word = 0;
  }
  if (setjmp(g_jump) == 0) {
    function();
  }
}

}  // namespace

int main() {
  static_cast<void>(metl::set_assert_handler(&save_stack));

  fail_in(&read_speed);
  CHECK(speed_on_stack());
  CHECK(!limit_on_stack());

  fail_in(&read_limit);
  CHECK(limit_on_stack());

  static_cast<void>(metl::set_assert_handler(nullptr));
  return metl_test::exit_code();
}

#else

int main() {
  return metl_test::skip("assert_stack_test", "the stack layout is that of Cortex-M");
}

#endif
