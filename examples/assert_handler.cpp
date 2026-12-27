// assert_handler.cpp
//
// What a product does when a METL check fails: put the outputs in a safe state,
// keep a record that survives the reset, reset, and report after the restart.
//
// The default is std::abort(). On a microcontroller that usually ends in an
// endless loop with the outputs as they were, so a heater that was on stays on.
// docs/ASSERT_HANDLER.md explains each step and what the target needs.
//
// The handler keeps to four rules, because the program it runs in is broken:
//
//   - it may run in an interrupt, with a lock held: it waits for nothing;
//   - little stack may be left: it has no buffers of its own;
//   - the object that failed may be damaged: it uses none;
//   - it can fail too: the second time it only resets.
//
// On a PC there is no reset. board::reset() starts boot() again instead and
// ends the program with its result, so main() sees every restart.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>

#include <metl/assert.hpp>
#include <metl/crc32.hpp>
#include <metl/delegate.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/lock.hpp>

namespace {

// ---- The record that survives a reset -----------------------------------------

struct failure_record {
  std::uint32_t failures;  // since the last time the device ran well
  std::uint32_t line;
  char expression[48];
  char file[48];
  std::uint32_t crc;  // of everything above; written last
};
// No padding: the CRC covers every byte.
static_assert(std::has_unique_object_representations_v<failure_record>);

// On a target: __attribute__((section(".noinit"))), a section that the start-up
// code does not clear. After power-on it holds random bits; the CRC tells.
failure_record g_record;

std::uint32_t record_crc() noexcept {
  return metl::crc32(&g_record, offsetof(failure_record, crc));
}

bool record_valid() noexcept {
  return g_record.crc == record_crc() && g_record.failures != 0;
}

// Copies the text, because the pointer means nothing after a firmware update.
// `keep_end` keeps the last characters: a path is told apart by its end.
template <std::size_t N>
void copy_text(char (&to)[N], const char* from, bool keep_end) noexcept {
  std::size_t length = 0;
  while (from[length] != '\0') {
    ++length;
  }
  if (keep_end && length > N - 1) {
    from += length - (N - 1);
  }
  std::size_t i = 0;
  for (; i < N - 1 && from[i] != '\0'; ++i) {
    to[i] = from[i];
  }
  for (; i < N; ++i) {
    to[i] = '\0';
  }
}

// ---- The board ------------------------------------------------------------------

int boot();

namespace board {

bool heater_on = false;
bool heater_driver_broken = false;  // makes the handler itself fail
bool handling_failure = false;      // ordinary RAM: cleared by every start

int resets = 0;                  // for the self-checks
bool heater_on_at_reset = true;  // for the self-checks

void heater_off() noexcept {
  if (heater_driver_broken) {
    METL_PANIC("heater driver");
  }
  heater_on = false;
}

// On a target: NVIC_SystemReset().
[[noreturn]] void reset() noexcept {
  heater_on_at_reset = heater_on;
  ++resets;
  heater_on = false;  // a reset takes the pins back to inputs
  handling_failure = false;
  const int result = boot();
  std::fflush(stdout);
  std::_Exit(result);
}

}  // namespace board

// ---- The handler ----------------------------------------------------------------

void on_failure(const char* expression, const char* file, int line) noexcept {
  if (board::handling_failure) {
    board::reset();  // the handler failed: do not try again
  }
  board::handling_failure = true;

  // No interrupt may switch an output back on. Never unlocked: the reset does it.
  static_cast<void>(metl::irq_lock::lock());

  // The record comes before the outputs, because it takes a short, fixed time and
  // cannot fail. If switching an output off fails, this failure is counted already;
  // otherwise the device would restart without end and never reach safe mode.
  g_record.failures = record_valid() ? g_record.failures + 1 : 1;
  g_record.line = static_cast<std::uint32_t>(line);
  copy_text(g_record.expression, expression, false);
  copy_text(g_record.file, file, true);
  g_record.crc = record_crc();

  board::heater_off();
  board::reset();
}

// ---- The application ------------------------------------------------------------

constexpr std::uint32_t kMaxFailures = 3;

metl::delegate<void(int)> g_on_sample;

// A mistake in the program: nobody set the callback. Calling an empty delegate is
// a broken contract, and one that METL checks at every hardening level.
void run_application() {
  board::heater_on = true;
  g_on_sample(20);
}

// A sender can send too much, and that is no reason to restart: try_push_back
// reports it, and the caller drops the rest.
bool receive(metl::fixed_vector<int, 4>& queue, int value) {
  return queue.try_push_back(value);
}

// Runs after every start. Returns 0 when each self-check held.
int boot() {
  // Before anything that can fail, and before interrupts are switched on.
  static_cast<void>(metl::set_assert_handler(&on_failure));
  static_cast<void>(metl::set_panic_handler(&on_failure));

  if (!record_valid()) {
    std::printf("assert_handler: power-on\n");
    run_application();
    return 1;
  }

  std::printf("assert_handler: restart after failure %u: %s, line %u of ...%s\n",
              static_cast<unsigned>(g_record.failures),
              g_record.expression,
              static_cast<unsigned>(g_record.line),
              g_record.file);

  if (board::resets == 1 && board::heater_on_at_reset) {
    return 2;  // self-check: the handler, not the reset, switched the heater off
  }

  if (g_record.failures < kMaxFailures) {
    // A device that runs well for a while sets `failures` back to 0. This one
    // fails again; the second time its handler fails as well.
    board::heater_driver_broken = true;
    run_application();
    return 3;
  }

  // Safe mode: the same failure came back after each reset, so another one will
  // not help. Keep the outputs off and wait for service.
  std::printf("assert_handler: safe mode\n");

  // ---- Self-checks --------------------------------------------------------------
  // Failure 1 reset once. Failure 2 made the handler fail, which reset without
  // another record. Failure 3 did the same.
  if (g_record.failures != kMaxFailures || board::resets != 3) {
    return 4;
  }
  if (g_record.line == 0) {
    return 5;
  }

  metl::fixed_vector<int, 4> queue;
  int dropped = 0;
  for (int i = 0; i < 6; ++i) {
    if (!receive(queue, i)) {
      ++dropped;
    }
  }
  return dropped == 2 && board::resets == 3 ? 0 : 6;
}

}  // namespace

int main() {
  return boot();
}
