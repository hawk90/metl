// The battery pack of an electric scooter: 16 cells, a charger, a motor, and two switches
// that can cut the pack off.
//
//   cell monitor chip -> I2C interrupt -> measuring task -> checks -> switches
//                                              |               -> balancing
//   over-current comparator -> interrupt ------|-------------> switches, at once
//   timer -> interrupt: is the measurement still fresh? -----> switches
//
// A cell that is charged too far can burn, so the question is always the same: are the
// switches open soon enough after something went wrong, and do they stay open?
//
// The trouble, one kind in each trial, at a random moment of a ride or a charge:
//
//   - a long way down with a full pack, so that braking charges it too far;
//   - a cell too empty or too hot;
//   - the monitor chip answers with damaged bytes, falls silent, or repeats old values;
//   - the wire to one cell breaks;
//   - too much current, also at the very moment when the program closes the switches;
//   - the main loop hangs.
//
// Single damaged answers and single wild values are no reason to stop in the middle of a
// road: they come in every trial, and the pack must ride on.
//
// After a fault the program starts again, as after a watchdog reset. The switches must
// stay open until someone has serviced the pack.
//
// The model holds the true cells and checks the switches in every step.

#include "board.hpp"
#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <metl/bit.hpp>
#include <metl/bitfield.hpp>
#include <metl/bitset.hpp>
#include <metl/coro/stepper.hpp>
#include <metl/crc8.hpp>
#include <metl/delegate.hpp>
#include <metl/expected.hpp>
#include <metl/fsm.hpp>
#include <metl/lock.hpp>
#include <metl/lookup_table.hpp>
#include <metl/mmio.hpp>
#include <metl/optional.hpp>
#include <metl/register_access.hpp>
#include <metl/span.hpp>

namespace {

constexpr std::size_t kCells = 16;
constexpr std::size_t kSensors = 2;  // temperatures
constexpr std::size_t kChannels = kCells + kSensors;

constexpr unsigned kOverCurrent = 0;
constexpr unsigned kI2c = 1;
constexpr unsigned kTimer = 2;

// ---- The registers of the switch chip ---------------------------------------------------------

using charge_switch = metl::bitfield_u32<0, 1>;
using discharge_switch = metl::bitfield_u32<1, 1>;
using charge_current = metl::bitfield_u32<8, 8>;  // in units of 100 mA
using bleed_cells = metl::bitfield_u32<16, 16>;   // a resistor across each of these cells

constexpr std::uint32_t kBothSwitches = charge_switch::mask | discharge_switch::mask;

volatile std::uint32_t g_switch_register = 0;
const metl::mmio_ptr<std::uint32_t> g_switches(&g_switch_register);

volatile std::uint32_t g_step = 0;  // the time, counted by the model

enum class reason : std::uint8_t {
  none,
  too_full,
  too_empty,
  too_hot,
  broken_wire,
  stuck,
  no_answer,
  stale,
  over_current
};

// Why the switches are open. It survives a restart, so it carries a CRC.
struct latch {
  std::uint8_t why;
  std::uint8_t crc;
};
volatile std::uint8_t g_latch_why = 0;
volatile std::uint8_t g_latch_crc = metl::crc8("\0", 1);

reason latched() noexcept {
  const latch l{metl::read_once(&g_latch_why), metl::read_once(&g_latch_crc)};
  // A record that is damaged says nothing, and then the switches stay open as well.
  return metl::crc8(&l.why, 1) == l.crc ? static_cast<reason>(l.why) : reason::stale;
}

// From any interrupt and from the main loop.
void trip(reason why) noexcept {
  const metl::scoped_lock<board::lock> masked;
  g_switches.clear_bits(kBothSwitches | charge_current::mask | bleed_cells::mask);
  if (latched() == reason::none) {  // the first reason counts
    const auto value = static_cast<std::uint8_t>(why);
    metl::write_once(&g_latch_why, value);
    metl::write_once(&g_latch_crc, metl::crc8(&value, 1));
  }
}

// The model asks for an over-current just before, or in the middle of, set_switches().
enum class moment { none, before, inside };
moment g_worst_moment = moment::none;

void worst_moment(moment here) {
  if (g_worst_moment == here) {
    g_worst_moment = moment::none;
    board::raise(kOverCurrent);
  }
}

// Closes switches and sets the rest, unless something tripped. An interrupt between the
// look and the write would open the switches, and this write would close them again.
void set_switches(std::uint32_t value) {
  worst_moment(moment::before);
  const metl::scoped_lock<board::lock> masked;
  if (latched() != reason::none) {
    return;
  }
  worst_moment(moment::inside);
  g_switches.write(value);
}

void on_over_current() {
  trip(reason::over_current);
}

// ---- The bus to the monitor chip -----------------------------------------------------------------

struct bus {
  volatile bool busy = false;
  volatile std::uint8_t channel = 0;
  volatile std::uint8_t bytes[3] = {};  // value, high byte first, and a CRC-8 over all of it
};
bus g_bus;

// The chip's answer, which the model writes before it raises the interrupt.
volatile std::uint8_t g_wire[3] = {};

void on_i2c() {
  if (!g_bus.busy) {
    return;
  }
  for (std::size_t i = 0; i < 3; ++i) {
    g_bus.bytes[i] = g_wire[i];
  }
  metl::compiler_barrier();
  g_bus.busy = false;
}

enum class bus_error { damaged };

metl::expected<std::uint16_t, bus_error> read_answer() {
  // The CRC covers the channel too: an answer to an older question is not taken.
  const std::array<std::uint8_t, 3> covered{g_bus.channel, g_bus.bytes[0], g_bus.bytes[1]};
  if (metl::crc8(metl::span<const std::uint8_t>(covered)) != g_bus.bytes[2]) {
    return metl::unexpected(bus_error::damaged);
  }
  return static_cast<std::uint16_t>((covered[1] << 8) | covered[2]);
}

// ---- Measuring: one channel after the other ----------------------------------------------------------

using readings = std::array<std::uint16_t, kChannels>;  // mV, and 0.1 degrees

class measuring final : public metl::coro::stepper {
 public:
  readings values{};
  std::uint32_t retries = 0;

 private:
  static constexpr std::uint32_t kPatience = 20;
  static constexpr int kTries = 4;

  metl::coro::step_result step() noexcept override {
    if (!waiting_) {
      g_bus.channel = static_cast<std::uint8_t>(channel_);
      metl::compiler_barrier();
      g_bus.busy = true;
      asked_ = g_step;
      waiting_ = true;
      return metl::coro::step_result::yield;
    }
    if (g_bus.busy && g_step - asked_ < kPatience) {
      return metl::coro::step_result::yield;
    }
    waiting_ = false;
    const bool answered = !g_bus.busy;
    g_bus.busy = false;
    if (const auto value = read_answer(); answered && value.has_value()) {
      values[channel_] = *value;
      tries_ = 0;
      return ++channel_ == kChannels ? metl::coro::step_result::done : metl::coro::step_result::yield;
    }
    ++retries;
    return ++tries_ == kTries ? metl::coro::step_result::error : metl::coro::step_result::yield;
  }

  void on_reset() noexcept override {
    channel_ = 0;
    tries_ = 0;
    waiting_ = false;
  }

  std::size_t channel_ = 0;
  int tries_ = 0;
  bool waiting_ = false;
  std::uint32_t asked_ = 0;
};

// ---- The timer interrupt: whatever the main loop does, old values are no values ------------------------

constexpr std::uint32_t kFreshFor = 900;  // steps; a round of measuring takes about 100
volatile std::uint32_t g_last_round = 0;
volatile bool g_running = false;

void on_timer() {
  if (g_running && g_step - g_last_round > kFreshFor) {
    trip(reason::stale);
  }
}

// ---- The pack
// ----------------------------------------------------------------------------------------------

constexpr std::uint16_t kFull = 4200;
constexpr std::uint16_t kTooFull = 4250;
constexpr std::uint16_t kTooEmpty = 2700;
constexpr std::uint16_t kTooHot = 600;
constexpr std::uint16_t kNoCell = 1000;  // no cell is that empty: the wire is broken
constexpr std::uint16_t kBalanced = 8;   // mV

enum class state { rest, ride, fill, top_up, full, tripped };
enum class event { key_on, key_off, plug, unplug, nearly_full, all_full, fault };

constexpr std::size_t kStates = 6;
using machine = metl::fsm<state, event, 14, kStates, kStates>;

// The display counts how often each state began and ended.
std::array<std::uint32_t, kStates> g_begun{};
std::array<std::uint32_t, kStates> g_ended{};
void begun(state s) {
  ++g_begun[static_cast<std::size_t>(s)];
}
void ended(state s) {
  ++g_ended[static_cast<std::size_t>(s)];
}
template <void (*Call)(state)>
std::array<machine::state_hook_type, kStates> hooks() {
  const auto call = metl::delegate<void(state)>::from_function<Call>();
  return {{{state::rest, call},
           {state::ride, call},
           {state::fill, call},
           {state::top_up, call},
           {state::full, call},
           {state::tripped, call}}};
}
const std::array<machine::state_hook_type, kStates> kEntry = hooks<&begun>();
const std::array<machine::state_hook_type, kStates> kExit = hooks<&ended>();

const std::array<machine::transition_type, 14> kRules{{
    {state::rest, event::key_on, state::ride, {}},
    {state::rest, event::plug, state::fill, {}},
    {state::ride, event::key_off, state::rest, {}},
    {state::fill, event::nearly_full, state::top_up, {}},
    {state::fill, event::unplug, state::rest, {}},
    {state::top_up, event::all_full, state::full, {}},
    {state::top_up, event::unplug, state::rest, {}},
    {state::full, event::unplug, state::rest, {}},
    {state::rest, event::fault, state::tripped, {}},
    {state::ride, event::fault, state::tripped, {}},
    {state::fill, event::fault, state::tripped, {}},
    {state::top_up, event::fault, state::tripped, {}},
    {state::full, event::fault, state::tripped, {}},
    {state::tripped, event::fault, state::tripped, {}},
}};

// What each state asks of the switches.
constexpr auto kSwitchesIn =
    metl::make_lookup_table<state, std::uint32_t>(std::array<metl::lookup_entry<state, std::uint32_t>, 6>{{
        {state::rest, 0},
        {state::ride, discharge_switch::mask},
        {state::fill, charge_switch::mask | charge_current::encode(50)},
        {state::top_up, charge_switch::mask | charge_current::encode(5)},
        {state::full, 0},
        {state::tripped, 0},
    }});

class pack {
 public:
  pack() {
    g_begun = {};
    g_ended = {};
    // After a restart: a pack that was tripped stays tripped.
    if (latched() != reason::none) {
      machine_.dispatch(event::fault);
      trip(latched());
    }
    g_last_round = g_step;
    g_running = true;
  }
  pack(const pack&) = delete;
  pack& operator=(const pack&) = delete;

  state now() const { return machine_.current_state(); }
  void tell(event e) {
    machine_.dispatch(e);
    check_states();
  }
  std::uint32_t retries() const { return measuring_.retries; }
  std::uint32_t rounds() const { return rounds_; }

  void run() {
    if (latched() != reason::none && machine_.current_state() != state::tripped) {
      machine_.dispatch(event::fault);  // an interrupt tripped
    }
    if (measuring_.poll()) {
      return;
    }
    CHECK(!measuring_.poll());  // finished: it asks the chip nothing more
    CHECK(!g_bus.busy);
    if (measuring_.is_error()) {
      trip(reason::no_answer);
    } else {
      judge(measuring_.values);
      ++rounds_;
      g_last_round = g_step;
    }
    measuring_.reset();
    check_states();
  }

 private:
  // One wild value is noise. The same trouble in two rounds is real.
  void judge(const readings& now) {
    metl::bitset<kChannels> wrong;
    reason why = reason::none;
    for (std::size_t i = 0; i < kChannels; ++i) {
      const reason r = i < kCells ? judge_cell(now[i]) : now[i] > kTooHot ? reason::too_hot : reason::none;
      if (r != reason::none) {
        wrong.set(i);
        why = suspect_.test(i) ? r : why;
      }
    }
    suspect_ = wrong;

    // Real cells always differ by a little from one round to the next.
    same_rounds_ = now == before_ ? same_rounds_ + 1 : 0;
    before_ = now;
    if (same_rounds_ == 3) {
      why = reason::stuck;
    }
    if (why != reason::none) {
      trip(why);
      machine_.dispatch(event::fault);
      return;
    }
    if (wrong.any()) {
      return;  // not with these values
    }

    std::uint16_t lowest = 0xFFFF;
    std::uint16_t highest = 0;
    for (std::size_t i = 0; i < kCells; ++i) {
      lowest = now[i] < lowest ? now[i] : lowest;
      highest = now[i] > highest ? now[i] : highest;
    }
    // These too must be true twice, for the same cell: a wild value can look like a full one.
    metl::bitset<kCells> nearly;
    bool nearly_twice = false;
    for (std::size_t i = 0; i < kCells; ++i) {
      if (now[i] >= kFull - 20) {
        nearly.set(i);
        nearly_twice = nearly_twice || nearly_full_.test(i);
      }
    }
    const bool all = lowest >= kFull - 20 && highest - lowest <= kBalanced;
    if (nearly_twice) {
      machine_.dispatch(event::nearly_full);
    }
    if (all && all_full_) {
      machine_.dispatch(event::all_full);
    }
    nearly_full_ = nearly;
    all_full_ = all;
    std::uint32_t value = kSwitchesIn.value_or(machine_.current_state(), 0);
    if (machine_.current_state() == state::top_up) {
      if (highest >= kFull) {
        value = charge_switch::insert(charge_current::insert(value, 0), 0);  // only bleed
      }
      value = bleed_cells::insert(value, choose_bleeding(now, lowest));
    }
    set_switches(value);
  }

  static reason judge_cell(std::uint16_t mv) {
    return mv < kNoCell     ? reason::broken_wire
           : mv > kTooFull  ? reason::too_full
           : mv < kTooEmpty ? reason::too_empty
                            : reason::none;
  }

  // The chip cannot bleed two neighbours, and more than four get too hot.
  static std::uint32_t choose_bleeding(const readings& now, std::uint16_t lowest) {
    metl::bitset<kCells> high;
    for (std::size_t i = 0; i < kCells; ++i) {
      if (now[i] > lowest + kBalanced / 2) {
        high.set(i);
      }
    }
    std::uint32_t chosen = 0;
    for (std::size_t i = high.find_first_set(); i != kCells && metl::popcount(chosen) < 4;
         i = high.find_next_set(i + 2)) {
      chosen |= std::uint32_t{1} << i;
    }
    return chosen;
  }

  // A state that has begun has ended, unless it is the one now.
  void check_states() const {
    for (std::size_t s = 0; s < kStates; ++s) {
      const std::uint32_t begun = g_begun[s] + (s == static_cast<std::size_t>(state::rest) ? 1u : 0u);
      CHECK_EQ(begun - g_ended[s], s == static_cast<std::size_t>(machine_.current_state()) ? 1u : 0u);
    }
  }

  machine machine_{state::rest, kRules, kEntry, kExit};
  measuring measuring_;
  metl::bitset<kChannels> suspect_;
  readings before_{};
  int same_rounds_ = 0;
  metl::bitset<kCells> nearly_full_;
  bool all_full_ = false;
  std::uint32_t rounds_ = 0;
};

// ---- The model: the true cells, the chip and the road
// ---------------------------------------------------------

enum class trouble {
  none,
  over_charge,
  deep_discharge,
  heat,
  damaged_bytes,
  silent_chip,
  old_values,
  broken_wire,
  over_current,
  over_current_while_closing,
  hanging_program,
  count
};

class scooter {
 public:
  explicit scooter(std::uint32_t seed) : dice_(seed) {}

  std::uint32_t slowest = 0;  // the longest from a fault to open switches
  std::uint32_t false_alarms = 0;
  std::uint32_t retries = 0;
  std::uint32_t wild_values = 0;
  int most_bleeding = 0;

  void trial(trouble what) {
    service();
    fill_cells(what == trouble::over_charge ? 4150 : 3500);
    pack_.emplace();
    const bool charging =
        what != trouble::over_charge && what != trouble::deep_discharge && dice_.percent(50);
    pack_->tell(charging ? event::plug : event::key_on);
    current_ = charging ? 0 : 40;
    run(500 + dice_.below(4000));
    if (pack_->now() == state::tripped) {
      ++false_alarms;
      return;
    }
    CHECK((g_switches.read() & kBothSwitches) != 0u);

    start(what);
    const std::uint32_t since = g_step;
    // The slow ones begin when the cell crosses the line, not when it starts to move.
    std::uint32_t crossed = what == trouble::over_charge || what == trouble::deep_discharge ? 0 : since;
    std::uint32_t opened = 0;
    for (int i = 0; i < 20000 && opened == 0; ++i) {
      step();
      if (crossed == 0 && beyond_limits()) {
        crossed = g_step;
      }
      if ((g_switches.read() & kBothSwitches) == 0 && latched() != reason::none) {
        opened = g_step;
      }
    }
    CHECK(opened != 0u);
    if (opened == 0) {
      std::printf("  trouble %d never opened the switches\n", static_cast<int>(what));
      return;
    }
    const std::uint32_t took = crossed == 0 ? 0 : opened - crossed;
    slowest = took > slowest ? took : slowest;
    CHECK(took <= kDeadline);
    CHECK(right_reason(what));

    // The watchdog restarts a hanging program; in the other cases someone tries a restart.
    // The trouble is over by then or not: the switches stay open either way.
    if (dice_.percent(50)) {
      end_trouble();
    }
    for (int again = 0; again < 2; ++again) {
      retries += pack_->retries();
      g_running = false;
      pack_.emplace();
      hangs_ = false;
      pack_->tell(event::key_on);
      pack_->tell(event::plug);
      for (int i = 0; i < 1500; ++i) {
        step();
        CHECK_EQ(g_switches.read() & (kBothSwitches | charge_current::mask | bleed_cells::mask), 0u);
      }
      CHECK(pack_->now() == state::tripped);
    }
  }

  // No trouble but noise: from half empty to full, with all cells alike at the end.
  void charge_fully() {
    service();
    fill_cells(3600);
    pack_.emplace();
    pack_->tell(event::plug);
    for (int i = 0; i < 400000 && pack_->now() != state::full; ++i) {
      if (pack_->now() == state::tripped) {
        break;
      }
      step();
    }
    CHECK(pack_->now() == state::full);
    std::int32_t low = cells_[0];
    std::int32_t high = cells_[0];
    for (const std::int32_t c : cells_) {
      low = c < low ? c : low;
      high = c > high ? c : high;
    }
    CHECK(high <= kFull * 1000 + 15000);
    CHECK(low >= kFull * 1000 - 30000);
    CHECK(high - low <= (kBalanced + 4) * 1000);
    retries += pack_->retries();
  }

 private:
  static constexpr std::uint32_t kDeadline = 1000;

  void service() {
    g_running = false;
    const std::uint8_t none = 0;
    g_latch_why = none;
    g_latch_crc = metl::crc8(&none, 1);
    g_switches.write(0);
    end_trouble();
    hangs_ = false;
    g_worst_moment = moment::none;
    g_bus.busy = false;
    temperature_ = 250;
  }

  void end_trouble() {
    active_ = trouble::none;
    current_ = 0;
    temperature_ = temperature_ > 400 ? 400 : temperature_;
  }

  void fill_cells(std::int32_t mv) {
    for (std::int32_t& c : cells_) {
      c = (mv + static_cast<std::int32_t>(dice_.below(60)) - 30) * 1000;
    }
  }

  void start(trouble what) {
    active_ = what;
    bad_ = dice_.below(kCells);
    switch (what) {
      case trouble::over_charge:
        current_ = -320;  // a long way down with a full pack: the motor charges it
        break;
      case trouble::heat:
        temperature_ = kTooHot + 50;
        break;
      case trouble::old_values:
        for (std::size_t i = 0; i < kChannels; ++i) {
          frozen_[i] = measure(i);
        }
        break;
      case trouble::over_current:
        board::raise(kOverCurrent);
        CHECK_EQ(g_switches.read() & kBothSwitches, 0u);  // in the interrupt itself
        break;
      case trouble::over_current_while_closing:
        g_worst_moment = dice_.percent(50) ? moment::before : moment::inside;
        break;
      case trouble::hanging_program:
        hangs_ = true;
        break;
      case trouble::deep_discharge:
      case trouble::damaged_bytes:
      case trouble::silent_chip:
      case trouble::broken_wire:  // read from active_ and bad_ at each measurement
      case trouble::none:
      case trouble::count:
        break;
    }
  }

  static bool right_reason(trouble what) {
    const reason why = latched();
    switch (what) {
      case trouble::over_charge:
      case trouble::deep_discharge:
      case trouble::broken_wire:  // and the neighbour of a broken wire reads double
        // A wild value in the second round can give the bad cell the wrong name.
        return why == reason::too_full || why == reason::too_empty || why == reason::broken_wire;
      case trouble::heat:
        return why == reason::too_hot;
      case trouble::damaged_bytes:
      case trouble::silent_chip:
        return why == reason::no_answer;
      case trouble::old_values:
        return why == reason::stuck;
      case trouble::over_current:
      case trouble::over_current_while_closing:
        return why == reason::over_current;
      case trouble::hanging_program:
        return why == reason::stale;
      case trouble::none:
      case trouble::count:
        break;
    }
    return false;
  }

  bool beyond_limits() const {
    for (const std::int32_t c : cells_) {
      if (c > (kTooFull + 2) * 1000 || c < (kTooEmpty - 2) * 1000) {
        return true;
      }
    }
    return false;
  }

  std::int32_t highest_cell() const {
    std::int32_t highest = cells_[0];
    for (const std::int32_t c : cells_) {
      highest = c > highest ? c : highest;
    }
    return highest;
  }

  void run(std::uint32_t steps) {
    while (steps-- > 0) {
      step();
    }
  }

  void step() {
    g_step = g_step + 1;
    flow();
    answer();
    board::raise(kTimer);
    if (!hangs_) {
      pack_->run();
    }
    if (latched() != reason::none) {
      CHECK_EQ(g_switches.read() & kBothSwitches, 0u);  // tripped: not closed for a moment
    }
    if (pack_->now() == state::top_up || pack_->now() == state::full) {
      CHECK(highest_cell() > (kFull - 40) * 1000);  // not because of a wild value
    }
  }

  // Microvolts per step. A cell that goes bad moves faster than the others.
  void flow() {
    const std::uint32_t r = g_switches.read();
    const auto charge =
        charge_switch::extract(r) != 0 ? static_cast<std::int32_t>(charge_current::extract(r)) : 0;
    const std::int32_t drain = discharge_switch::extract(r) != 0 ? current_ : 0;
    const std::uint32_t bleed = bleed_cells::extract(r);
    CHECK((bleed & (bleed << 1)) == 0u);  // never two neighbours
    int bleeding = 0;
    for (std::size_t i = 0; i < kCells; ++i) {
      bleeding += static_cast<int>(bleed >> i & 1u);
    }
    CHECK(bleeding <= 4);
    most_bleeding = bleeding > most_bleeding ? bleeding : most_bleeding;
    for (std::size_t i = 0; i < kCells; ++i) {
      cells_[i] += charge * 2 - drain / 8 - ((bleed >> i & 1u) != 0 ? 12 : 0);
    }
    if (active_ == trouble::deep_discharge && drain != 0) {
      cells_[bad_] -= 400;
    }
  }

  std::uint16_t measure(std::size_t channel) {
    const auto noise = static_cast<std::int32_t>(dice_.below(3)) - 1;
    if (channel >= kCells) {
      return static_cast<std::uint16_t>(temperature_ + noise);
    }
    std::int32_t mv = cells_[channel] / 1000 + noise;
    if (active_ == trouble::broken_wire && channel == bad_) {
      mv = 5 + noise;
    }
    if (active_ == trouble::broken_wire && channel == (bad_ + 1) % kCells) {
      mv *= 2;
    }
    // Single ones: never twice in a row for one cell, and none in the values that stick.
    if (dice_.below(1500) == 0 && g_step - last_wild_[channel] > 1000 && active_ != trouble::old_values) {
      last_wild_[channel] = g_step;
      ++wild_values;
      mv = static_cast<std::int32_t>(dice_.percent(50) ? dice_.below(9000) : kFull);
    }
    return static_cast<std::uint16_t>(mv);
  }

  // The chip answers after a while, if at all.
  void answer() {
    if (!g_bus.busy || active_ == trouble::silent_chip || dice_.percent(60)) {
      return;
    }
    const bool noise = dice_.percent(4) && bad_in_a_row_ < 2;
    bad_in_a_row_ = noise ? bad_in_a_row_ + 1 : 0;
    if (noise && dice_.percent(25)) {
      return;
    }
    const std::uint8_t channel = g_bus.channel;
    const std::uint16_t value = active_ == trouble::old_values ? frozen_[channel] : measure(channel);
    const std::array<std::uint8_t, 3> covered{
        channel, static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)};
    g_wire[0] = covered[1];
    g_wire[1] = covered[2];
    g_wire[2] = metl::crc8(metl::span<const std::uint8_t>(covered));
    if (active_ == trouble::damaged_bytes || noise) {
      const std::uint32_t which = dice_.below(3);
      g_wire[which] = static_cast<std::uint8_t>(g_wire[which] ^ (1u << dice_.below(8)));
    }
    board::raise(kI2c);
  }

  dice dice_;
  metl::optional<pack> pack_;
  std::array<std::int32_t, kCells> cells_{};  // microvolts
  std::array<std::uint16_t, kChannels> frozen_{};
  std::array<std::uint32_t, kChannels> last_wild_{};
  int bad_in_a_row_ = 0;  // answers lost or damaged by noise: two at the most
  std::int32_t temperature_ = 250;
  std::int32_t current_ = 0;
  std::size_t bad_ = 0;
  trouble active_ = trouble::none;
  bool hangs_ = false;
};

}  // namespace

int main() {
  const auto seed = static_cast<std::uint32_t>(METL_SCENARIO_SEED);
  std::printf("battery_pack_test: seed %lu\n", static_cast<unsigned long>(seed));
  // The I2C interrupt means that an answer is there, so no timer raises it.
  board::start({&on_over_current, &on_i2c, &on_timer}, 1u << kTimer);

  static scooter s(seed);
  constexpr int kTrials = 4;
  for (int i = 0; i < kTrials; ++i) {
    for (int t = 1; t < static_cast<int>(trouble::count); ++t) {
      s.trial(static_cast<trouble>(t));
    }
  }
  s.charge_fully();
  board::stop();

  CHECK_EQ(s.false_alarms, 0u);
  CHECK(s.retries > 100u);
  CHECK(s.wild_values > 10u);
  CHECK_EQ(s.most_bleeding, 4);  // it does use what it may
  std::printf("  %d trials; slowest %lu, false alarms %lu, retries %lu, wild values %lu\n",
              kTrials * (static_cast<int>(trouble::count) - 1),
              static_cast<unsigned long>(s.slowest),
              static_cast<unsigned long>(s.false_alarms),
              static_cast<unsigned long>(s.retries),
              static_cast<unsigned long>(s.wild_values));
  return metl_test::exit_code();
}
