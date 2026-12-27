// The drive of a machine axis: a motor, an encoder on its shaft, and a program that must
// bring the axis to the place it was told.
//
//   comparator -> interrupt 0: too much current, the output goes off at once
//   PWM timer  -> interrupt 1: encoder -> position and speed control -> output, log
//   index mark -> interrupt 2: one per turn, takes the time of the turn
//   main loop: new targets and new gains while the axis moves, the log, faults
//
// What goes wrong: the axis is blocked, the load jumps, the current gets too high at any
// moment, also between the control loop's last look and its write to the output; the main
// loop is late and the log overflows; the 16-bit encoder and the 16-bit clock wrap many
// times.
//
// The model moves the motor in every period. It knows the true position, time and
// current, and that:
//
//   - the output is off from the over-current interrupt until the fault is cleared;
//   - the control loop never sees half of a new set of parameters;
//   - the axis arrives, whatever happened on the way.

#include "board.hpp"
#include "metl_check.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <metl/atomic_handle.hpp>
#include <metl/atomic_ref.hpp>
#include <metl/lock.hpp>
#include <metl/once_flag.hpp>
#include <metl/spsc_queue.hpp>
#include <metl/tick_extender.hpp>
#include <metl/versioned_handle.hpp>
#include <metl/wait.hpp>

namespace {

constexpr unsigned kOverCurrent = 0;
constexpr unsigned kControl = 1;
constexpr unsigned kIndex = 2;

dice g_dice(static_cast<std::uint32_t>(METL_SCENARIO_SEED));  // main loop only

// ---- The motor ----------------------------------------------------------------------------------

// Moved by the control interrupt, before the program's part of it runs.
struct motor {
  static constexpr std::int32_t kCountsPerTurn = 1024;
  static constexpr std::uint32_t kPeriod = 200;  // clock counts between two control interrupts

  std::int64_t position = 0;  // encoder counts
  std::int32_t speed = 0;     // 1/256 counts in each period
  std::int32_t rest = 0;      // the part of a count that is not on the encoder yet
  std::uint64_t time = 65000;
  int blocked_for = 0;
  std::uint32_t noise = 12345;

  volatile std::int32_t output = 0;  // -1000 .. 1000
  volatile std::int32_t load = 0;
  volatile bool blocked = false;
  volatile std::uint16_t encoder = 0;
  volatile std::uint16_t clock = 65000;
  volatile std::int32_t adc = 0;

  std::int32_t true_current() const { return output - speed / 40; }

  void move() {
    time += kPeriod;
    clock = static_cast<std::uint16_t>(time);
    speed += (output * 40 - load * 40 - speed) / 64;
    if (blocked) {
      speed = 0;
      if (++blocked_for == 20) {
        board::raise(kOverCurrent);
      }
    } else {
      blocked_for = 0;
    }
    const std::int64_t before = turn();
    rest += speed;
    const std::int32_t whole = rest / 256;
    rest -= whole * 256;
    position += whole;
    encoder = static_cast<std::uint16_t>(position);
    if (turn() != before) {
      board::raise(kIndex);
    }
    noise = noise * 1664525u + 1013904223u;
    adc = kAdcOffset + true_current() + static_cast<std::int32_t>(noise >> 30) - 1;
  }

  static constexpr std::int32_t kAdcOffset = 2071;

 private:
  std::int64_t turn() const { return (position + (std::int64_t{1} << 40)) / kCountsPerTurn; }
};
motor g_motor;

// ---- Time ---------------------------------------------------------------------------------------

metl::tick_extender<16, board::lock> g_ticks;

std::uint64_t now() {
  return g_ticks.now([] { return static_cast<std::uint16_t>(g_motor.clock); });
}

std::uint64_t true_time() {
  const metl::scoped_lock<board::lock> masked;
  return g_motor.time;
}

// ---- Parameters: changed while the axis moves -------------------------------------------------------

struct parameters {
  std::uint16_t generation;
  std::int32_t target;
  std::int32_t top_speed;  // counts in each period
  std::int32_t proportional;
  std::int32_t integral;
  std::int32_t sum;  // of all others
};

constexpr std::int32_t sum_of(const parameters& p) {
  return p.generation + p.target + p.top_speed + p.proportional + p.integral;
}

using slot_handle = metl::versioned_handle<parameters>;

#if defined(__ARM_ARCH_6M__)
// No compare-exchange in this core, so no atomic_handle.
class handle_cell {
 public:
  slot_handle load(std::memory_order /*order*/) const {
    const metl::scoped_lock<board::lock> masked;
    return value_;
  }
  void store(slot_handle h, std::memory_order /*order*/) {
    const metl::scoped_lock<board::lock> masked;
    value_ = h;
  }

 private:
  slot_handle value_;
};
#else
using handle_cell = metl::atomic_handle<slot_handle>;
#endif

// The control loop keeps one set for eight periods, so the main loop must know which one
// it still uses: with three slots there is always one that nobody looks at.
std::array<parameters, 3> g_slots{};
handle_cell g_newest;
handle_cell g_in_use;

// ---- The log --------------------------------------------------------------------------------------

struct sample {
  std::uint32_t number;
  std::int32_t current;
  std::int32_t true_current;
};
metl::spsc_queue<sample, 16> g_log;

// A block that a tool also reads from outside, so its layout is plain words.
struct status_block {
  std::uint32_t periods;
  std::uint32_t lost;
};
alignas(metl::atomic_ref<std::uint32_t>::required_alignment) status_block g_status{};

// ---- Interrupt 0 ------------------------------------------------------------------------------------

volatile bool g_fault = false;
volatile std::uint32_t g_faults = 0;

void on_over_current() {
  g_motor.output = 0;
  g_fault = true;
  g_faults = g_faults + 1;
}

// The model asks for an over-current just before, or in the middle of, the write.
enum class moment { none, before, inside };
volatile moment g_worst_moment = moment::none;

void worst_moment(moment here) {
  if (g_worst_moment == here) {
    g_worst_moment = moment::none;
    board::raise(kOverCurrent);
  }
}

void set_output(std::int32_t value) {
  worst_moment(moment::before);
  {
    const metl::scoped_lock<board::lock> masked;
    if (!g_fault) {
      worst_moment(moment::inside);
      g_motor.output = value;
    }
  }
  const metl::scoped_lock<board::lock> masked;
  if (g_fault) {
    CHECK_EQ(g_motor.output, 0);
  }
}

// ---- What the current sensor shows without current: measured once ---------------------------------------

metl::once_flag<board::lock> g_calibrated;
volatile std::int32_t g_zero_sum = 0;
volatile int g_zero_count = 0;
std::int32_t g_zero = 0;
volatile std::uint32_t g_calibrations = 0;
volatile std::uint32_t g_refused = 0;

void idle();

bool calibrated() {
  return metl::try_call_once(g_calibrated, [] {
    g_calibrations = g_calibrations + 1;
    while (g_zero_count < 16) {
      board::raise(kIndex);  // someone turns the shaft by hand while the program starts
      idle();
    }
    g_zero = g_zero_sum / 16;
  });
}

// ---- Interrupt 1: the control loop ------------------------------------------------------------------------

class control_loop {
 public:
  void run() {
    g_motor.move();
    metl::atomic_ref<std::uint32_t> periods(g_status.periods);
    const std::uint32_t number = periods.load(std::memory_order_relaxed) + 1;
    periods.store(number, std::memory_order_relaxed);
    CHECK_EQ(now(), g_motor.time);
    metl::send_event();

    // The encoder wraps in both directions: the difference is what counts.
    const std::uint16_t encoder = g_motor.encoder;
    const auto moved = static_cast<std::int16_t>(static_cast<std::uint16_t>(encoder - encoder_));
    encoder_ = encoder;
    position_ += moved;
    CHECK(position_ == g_motor.position);

    if (!g_calibrated.is_done()) {
      if (g_zero_count < 16) {
        g_zero_sum = g_zero_sum + g_motor.adc;
        g_zero_count = g_zero_count + 1;
      }
      return;
    }
    const sample s{number, g_motor.adc - g_zero, g_motor.true_current()};
    if (!g_log.try_push(s)) {
      metl::atomic_ref<std::uint32_t> lost(g_status.lost);
      lost.store(lost.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }

    if (number % 8 == 0) {
      const slot_handle newest = g_newest.load(std::memory_order_acquire);
      g_in_use.store(newest, std::memory_order_release);
      in_use_ = newest;
    }
    if (!in_use_.valid()) {
      return;
    }
    const parameters& p = g_slots[in_use_.index()];
    CHECK_EQ(p.generation, in_use_.generation());
    CHECK_EQ(p.sum, sum_of(p));
    check_speed(p.top_speed);
    if (g_fault) {
      integral_ = 0;
      set_output(0);
      return;
    }
    set_output(control(p, moved));
  }

 private:
  // Speeds are in 1/16 counts for each period here.
  std::int32_t control(const parameters& p, std::int32_t moved) {
    const std::int64_t way = p.target - position_;
    const std::int32_t top = p.top_speed * 16;
    const std::int32_t wanted = clamp(static_cast<std::int32_t>(way / 8), top);
    const std::int32_t error = wanted - moved * 16;
    integral_ = clamp(integral_ + p.integral * error, 1000 * 256);
    return clamp((p.proportional * error + integral_) / 256, 1000);
  }

  // After a change to a lower speed the axis may take its time to slow down.
  void check_speed(std::int32_t top_speed) {
    allowed_ = top_speed > allowed_ ? top_speed : allowed_ - (allowed_ - top_speed + 127) / 128;
    const std::int32_t speed = g_motor.speed < 0 ? -g_motor.speed : g_motor.speed;
    CHECK(speed / 256 <= allowed_ * 3 / 2 + 40);
  }

  static std::int32_t clamp(std::int32_t value, std::int32_t limit) {
    return value > limit ? limit : value < -limit ? -limit : value;
  }

  std::uint16_t encoder_ = 0;
  std::int64_t position_ = 0;
  std::int32_t integral_ = 0;
  std::int32_t allowed_ = 0;
  slot_handle in_use_;
};
control_loop g_control;

void on_control() {
  g_control.run();
}

// ---- Interrupt 2: one mark for each turn
// --------------------------------------------------------------------

volatile std::uint32_t g_marks = 0;
std::uint64_t g_last_mark = 0;

void on_index() {
  g_marks = g_marks + 1;
  if (!calibrated()) {
    g_refused = g_refused + 1;  // the main loop is at it
    return;
  }
  const std::uint64_t before = true_time();
  const std::uint64_t t = now();
  const std::uint64_t after = true_time();
  CHECK(t >= before);
  CHECK(t <= after);
  CHECK(t >= g_last_mark);
  g_last_mark = t;
}

// ---- The main loop
// ---------------------------------------------------------------------------------------------

// Sleeps until the next period. On the target the timer brings some of them.
void idle() {
  board::raise(kControl);
  metl::wait_for_event();
}

class machine {
 public:
  std::uint32_t received = 0;
  std::uint32_t gaps = 0;
  std::uint32_t changes = 0;
  std::uint32_t cleared = 0;

  void start() {
    board::raise(kControl);
    CHECK(calibrated());
    CHECK(calibrated());
    CHECK(g_zero - motor::kAdcOffset <= 2);
    CHECK(motor::kAdcOffset - g_zero <= 2);
  }

  void move_to(std::int32_t target) {
    target_ = target;
    change_parameters();
    int there = 0;
    for (int i = 0; i < 30000 && there < 100; ++i) {
      idle();
      if (i < 1500) {
        disturb();
      } else if (i == 1500) {
        g_motor.blocked = false;
      }
      if (g_fault) {
        clear_fault();
      }
      if (g_dice.percent(20)) {
        read_log();
      }
      check_time();
      there = i > 1500 && distance() <= 24 ? there + 1 : 0;
    }
    CHECK_EQ(there, 100);
  }

  void finish() {
    read_log();
    const std::uint32_t lost = metl::atomic_ref<std::uint32_t>(g_status.lost).load();
    CHECK(gaps <= lost);
    CHECK_EQ(received + lost, g_status.periods - first_ + 1);
  }

 private:
  void change_parameters() {
    const slot_handle newest = g_newest.load(std::memory_order_relaxed);
    const slot_handle in_use = g_in_use.load(std::memory_order_acquire);
    std::uint16_t free = 0;
    while ((newest.valid() && free == newest.index()) || (in_use.valid() && free == in_use.index())) {
      ++free;
    }
    generation_ = static_cast<std::uint16_t>(generation_ == 0xFFFF ? 1 : generation_ + 1);
    parameters& p = g_slots[free];
    // The interrupt comes between any two of these.
    p.generation = generation_;
    disturb_here();
    p.target = target_;
    disturb_here();
    p.top_speed = static_cast<std::int32_t>(20 + g_dice.below(80));
    p.proportional = static_cast<std::int32_t>(100 + g_dice.below(60));
    disturb_here();
    p.integral = static_cast<std::int32_t>(3 + g_dice.below(3));
    disturb_here();
    p.sum = sum_of(p);
    g_newest.store(slot_handle(free, generation_), std::memory_order_release);
    ++changes;
  }

  static void disturb_here() {
    if (g_dice.percent(30)) {
      board::raise(kControl);
    }
  }

  void disturb() {
    switch (g_dice.below(500)) {
      case 0:
        board::raise(kOverCurrent);
        CHECK_EQ(g_motor.output, 0);  // off when the interrupt returns
        break;
      case 1:
        g_worst_moment = moment::before;
        break;
      case 2:
        g_worst_moment = moment::inside;
        break;
      case 3:
        g_motor.blocked = true;
        break;
      case 4:
      case 5:
        g_motor.load = static_cast<std::int32_t>(g_dice.below(300)) - 150;
        break;
      case 6:
      case 7:
      case 8:
      case 9:
        change_parameters();
        break;
      case 10:
        for (int i = 0; i < 40; ++i) {  // the main loop is late
          board::raise(kControl);
        }
        break;
      default:
        break;
    }
  }

  void clear_fault() {
    for (std::uint32_t i = g_dice.below(50); i > 0; --i) {
      idle();
      CHECK_EQ(g_motor.output, 0);
    }
    g_motor.blocked = false;
    g_fault = false;
    ++cleared;
  }

  void read_log() {
    sample s{};
    while (g_log.try_pop(s)) {
      if (received == 0) {
        first_ = s.number;  // the log was empty, so this one is never lost
        number_ = s.number - 1;
      }
      CHECK(s.number > number_);
      gaps += s.number - number_ - 1;
      number_ = s.number;
      ++received;
      const std::int32_t off = s.current - s.true_current;
      CHECK(off >= -4);
      CHECK(off <= 4);
    }
  }

  void check_time() {
    const std::uint64_t before = true_time();
    const bool interrupted = g_dice.percent(10);
    const std::uint64_t t = g_ticks.now([interrupted] {
      const std::uint16_t read = g_motor.clock;
      if (interrupted) {
        board::raise(kControl);  // which asks for the time as well
      }
      return read;
    });
    const std::uint64_t after = true_time();
    CHECK(t >= before);
    CHECK(t <= after);
    CHECK(now() >= t);
  }

  std::int64_t distance() const {
    const metl::scoped_lock<board::lock> masked;
    const std::int64_t d = g_motor.position - target_;
    return d < 0 ? -d : d;
  }

  std::int32_t target_ = 0;
  std::uint16_t generation_ = 65500;  // it wraps during the test
  std::uint32_t first_ = 0;
  std::uint32_t number_ = 0;
};

}  // namespace

int main() {
  std::printf("motor_drive_test: seed %lu\n", static_cast<unsigned long>(METL_SCENARIO_SEED));
  static machine m;
  board::start({&on_over_current, &on_control, &on_index}, 1u << kControl);
  m.start();
  for (int i = 0; i < 12; ++i) {
    m.move_to(static_cast<std::int32_t>(g_dice.below(200000)) - 100000);
  }
  board::stop();
  m.finish();

  CHECK_EQ(g_calibrations, 1u);
  CHECK(g_refused > 0u);
  const std::uint32_t lost = metl::atomic_ref<std::uint32_t>(g_status.lost).load();
  CHECK(m.received > 1000u);
  CHECK(lost > 0u);
  CHECK(g_faults > 5u);
  CHECK(g_marks > 100u);
  CHECK(now() > 10u * 65536u);
  std::printf("  %lu periods; faults %lu, cleared %lu, changes %lu, marks %lu, lost %lu\n",
              static_cast<unsigned long>(g_status.periods),
              static_cast<unsigned long>(g_faults),
              static_cast<unsigned long>(m.cleared),
              static_cast<unsigned long>(m.changes),
              static_cast<unsigned long>(g_marks),
              static_cast<unsigned long>(lost));
  return metl_test::exit_code();
}
