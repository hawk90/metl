// low_power_loop.cpp
//
// The main loop of a battery device: run what is due, then sleep until the next
// deadline or until an interrupt brings work.
//
// Four things go wrong in such a loop, and this one handles each:
//
//   - THE RACE. An interrupt brings work after the loop looked for it and before the
//     core sleeps. The work then waits until something else wakes the core. Here
//     metl::wait_for_event() solves it: an interrupt that was taken sets the event
//     register, and with that set WFE returns at once.
//   - The deadline has passed already. There is no time to sleep, and a wake-up timer
//     set to a moment in the past may never fire.
//   - The next deadline is further away than the timer can count, or there is none.
//     Then sleep in parts. A clock made by tick_extender needs that anyway: it must be
//     read at least once in each period of its counter.
//   - Deep sleep stops the counter. A clock that keeps running measures the time slept,
//     and the loop adds it.
//
// Modelled with a simulated board, so that the example is deterministic: it plays 10 s
// twice, with and without deep sleep, checks when each thing ran, and counts how often
// the core woke up for nothing. It returns non-zero if a check fails.
// tests/control/firmware_irq_test.cpp does the same with real interrupts under QEMU.

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <metl/coro/deadline_scheduler.hpp>
#include <metl/optional.hpp>
#include <metl/spsc_queue.hpp>
#include <metl/tick_extender.hpp>

namespace {

using tick = std::uint64_t;  // microseconds

constexpr tick kMs = 1000;
constexpr tick kNever = ~tick{0};

// Interrupt -> main loop. The handler only queues; the loop decides what to do.
struct button_press {};
metl::spsc_queue<button_press, 4> g_presses;

void button_handler() {
  // A full queue already holds enough presses to wake the loop.
  static_cast<void>(g_presses.try_push(button_press{}));
}

// ---- The simulated board ------------------------------------------------------------

namespace board {

tick time = 0;     // the real time, which no program can read
tick stopped = 0;  // how long the 1 MHz counter has stood still
bool event_register = false;
tick timer_at = kNever;
tick pressed_at = 0;

// When the user presses the button. kWorstMoment: just before the core sleeps.
constexpr tick kPresses[] = {1234567, 4000000, 9300000};
constexpr std::size_t kPressCount = sizeof(kPresses) / sizeof(kPresses[0]);
std::size_t next_press = 0;
tick worst_moment = 0;  // the first sleep after this time meets an interrupt

int sleeps = 0;
tick asleep = 0;

void start() {
  time = 0;
  stopped = 0;
  event_register = false;
  timer_at = kNever;
  next_press = 0;
  worst_moment = 5000000;
  sleeps = 0;
  asleep = 0;
}

void press(tick at) {
  pressed_at = at;
  button_handler();
  event_register = true;  // returning from an interrupt sets it
}

// Everything the program does takes time, and interrupts arrive meanwhile.
void run(tick duration) {
  time += duration;
  while (next_press < kPressCount && kPresses[next_press] <= time) {
    press(kPresses[next_press]);
    ++next_press;
  }
  if (timer_at <= time) {
    timer_at = kNever;
    event_register = true;
  }
}

// The counter: 16 bits at 1 MHz, so it wraps every 65 ms.
std::uint16_t read_counter() noexcept {
  return static_cast<std::uint16_t>(time - stopped);
}

// A one-shot timer. In deep sleep it runs from a slow clock that does not stop.
void start_wake_timer(tick duration) {
  timer_at = time + duration;
}

// The WFE instruction, which is metl::wait_for_event() on a target.
void wait_for_event() {
  if (worst_moment <= time) {
    worst_moment = kNever;
    press(time);
  }
  if (event_register) {
    event_register = false;
    return;
  }
  ++sleeps;
  tick wake = timer_at;
  if (next_press < kPressCount && kPresses[next_press] < wake) {
    wake = kPresses[next_press];
  }
  asleep += wake - time;
  run(wake - time);
}

// The same with the counter's clock off. Returns the time slept, measured by the slow
// clock. A 32768 Hz one is off by up to 30 us per sleep; where that adds up, use the
// slow clock for the deadlines too.
tick deep_sleep() {
  const tick before = time;
  wait_for_event();
  stopped += time - before;
  return time - before;
}

}  // namespace board

// ---- The device -------------------------------------------------------------------------

// The counter wraps every 65 ms, so read it twice as often.
constexpr tick kLongestSleep = 32 * kMs;
// In deep sleep the counter stands still, so only the slow timer sets a limit.
constexpr tick kLongestDeepSleep = 2000 * kMs;
// Waking from deep sleep takes long; for a short wait it costs more than it saves.
constexpr tick kWorthDeepSleep = 5 * kMs;

constexpr tick kMeasureEvery = 250 * kMs;
constexpr int kMeasurements = 32;     // for 8 s; after that nothing has a deadline
constexpr int kSlowMeasurement = 16;  // at 4 s, when the button is pressed as well
constexpr tick kBlink = 30 * kMs;

struct device {
  metl::tick_extender<16> counter;
  tick deep_slept = 0;
  metl::coro::deadline_scheduler<4, tick> tasks;
  bool led = false;

  // For the self-checks.
  int measurements = 0;
  int blinks = 0;
  tick led_off_due = 0;
  tick busy_until = 0;  // nothing can run while a task keeps the core
  tick latest = 0;      // the longest that anything waited for no reason, in real time

  tick now() { return counter.now(&board::read_counter) + deep_slept; }

  void note_delay(tick wanted) {
    const tick late = board::time - (wanted > busy_until ? wanted : busy_until);
    latest = late > latest ? late : latest;
  }

  static metl::optional<tick> measure(void* self, tick) noexcept {
    auto& d = *static_cast<device*>(self);
    ++d.measurements;
    const tick due = static_cast<tick>(d.measurements) * kMeasureEvery;
    d.note_delay(due);
    if (d.measurements == kSlowMeasurement) {
      // The LED's deadline passes meanwhile. The task waits for its sensor with WFE as
      // well, which uses up the event that would have hidden a mistake below.
      board::run(40 * kMs);
      board::event_register = false;
      d.busy_until = board::time;
    }
    if (d.measurements == kMeasurements) {
      return metl::nullopt;
    }
    return due + kMeasureEvery;  // from the deadline, not from now: no drift
  }

  static metl::optional<tick> led_off(void* self, tick) noexcept {
    auto& d = *static_cast<device*>(self);
    d.led = false;
    d.note_delay(d.led_off_due);
    return metl::nullopt;
  }

  // Returns whether there was anything to do.
  bool run_ready() {
    bool worked = false;
    button_press press;
    while (g_presses.try_pop(press)) {
      worked = true;
      note_delay(board::pressed_at);
      if (!led) {
        led = true;
        ++blinks;
        led_off_due = board::time + kBlink;
        tasks.schedule(this, &led_off, now() + kBlink);
      }
    }
    return tasks.run_due(now()) != 0 || worked;
  }

  void sleep_until_work(bool may_sleep_deep) {
    // How long? To the next deadline, or as long as possible if there is none.
    const tick longest = may_sleep_deep ? kLongestDeepSleep : kLongestSleep;
    tick wait = longest;
    if (const auto next = tasks.next_deadline()) {
      const tick at = now();
      if (*next <= at) {
        return;  // due already: do not set a timer to the past
      }
      wait = *next - at < longest ? *next - at : longest;
    }

    // Set the timer first and look at the queue last. An interrupt after this look
    // sets the event register, and the wait returns at once.
    board::start_wake_timer(wait);
    if (!g_presses.empty()) {
      return;
    }
    if (may_sleep_deep && wait >= kWorthDeepSleep) {
      deep_slept += board::deep_sleep();
    } else {
      board::wait_for_event();
    }
  }
};

struct result {
  int sleeps;
  int for_nothing;  // sleeps that ended with nothing to do
};

result run_for_10_s(device& d, bool may_sleep_deep) {
  board::start();
  d.tasks.schedule(&d, &device::measure, kMeasureEvery);
  int for_nothing = 0;
  bool slept = false;
  while (board::time < 10000 * kMs) {
    board::run(5);  // what one pass costs
    const bool worked = d.run_ready();
    for_nothing += slept && !worked ? 1 : 0;
    const int before = board::sleeps;
    d.sleep_until_work(may_sleep_deep);
    slept = board::sleeps != before;
  }
  return {board::sleeps, for_nothing};
}

bool check(const char* mode, const device& d, const result& r) {
  std::printf("low_power_loop: %s: asleep %llu.%02llu%%, %d sleeps, %d ended for nothing, latest %llu us\n",
              mode,
              static_cast<unsigned long long>(board::asleep * 100 / board::time),
              static_cast<unsigned long long>(board::asleep * 10000 / board::time % 100),
              r.sleeps,
              r.for_nothing,
              static_cast<unsigned long long>(d.latest));
  // Each press was answered and each measurement made, none later than two passes of
  // the loop: also the press at the worst moment, and the one without any deadline.
  return d.measurements == kMeasurements && d.blinks == static_cast<int>(board::kPressCount) + 1 && !d.led &&
         d.latest <= 10 && board::asleep * 100 >= board::time * 99;
}

}  // namespace

int main() {
  device light;
  const result in_parts = run_for_10_s(light, false);
  if (!check("light sleep", light, in_parts)) {
    return 1;
  }

  device deep;
  const result long_sleeps = run_for_10_s(deep, true);
  if (!check("deep sleep ", deep, long_sleeps)) {
    return 2;
  }
  // The clock is right although its counter stood still for most of the time.
  if (deep.now() != board::time) {
    return 3;
  }
  // Sleeping in parts is what wakes a device for nothing.
  if (long_sleeps.for_nothing * 10 > in_parts.for_nothing) {
    return 4;
  }
  return 0;
}
