// A 3D printer that takes its moves from a PC over a bad cable.
//
//   PC -> UART interrupt -> byte ring -> lines -> macros -> planned moves -> step interrupt
//
// The PC numbers its lines and adds a CRC. (Many printers use a checksum of 8 bits, and one
// damaged line in 256 passes that.) The printer asks again for what it did not get. Moves wait in a queue
// that looks ahead, so that the head does not stop at every corner, and an interrupt makes the single steps.
//
// The trouble, all of it in one run:
//
//   - bytes are lost, damaged and doubled, in both directions, and lines run together;
//   - lines are longer than the buffer;
//   - macros call macros, some deeper than the printer allows;
//   - the queue runs empty in the middle of the print, when the PC is slow;
//   - someone pauses the print, and the head parks before it goes on;
//   - someone hits the stop button, at any moment.
//
// What must hold: the head ends exactly where the PC wanted it, to the step. No line is
// done twice or left out. The head never takes a corner faster than it may, and it can
// always still brake. After the stop button there is not one more step.
//
// The PC is the model: it works out by itself where the head must be.

#include "board.hpp"
#include "metl_check.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <metl/crc32.hpp>
#include <metl/expected.hpp>
#include <metl/fixed_deque.hpp>
#include <metl/fixed_queue.hpp>
#include <metl/fixed_stack.hpp>
#include <metl/fixed_string.hpp>
#include <metl/format.hpp>
#include <metl/monotonic_buffer.hpp>
#include <metl/parse.hpp>
#include <metl/span.hpp>
#include <metl/spsc_byte_ring.hpp>
#include <metl/spsc_queue.hpp>

namespace {

struct point {
  std::int32_t x = 0;  // steps, 0.01 mm each
  std::int32_t y = 0;
  friend bool operator==(const point& a, const point& b) noexcept { return a.x == b.x && a.y == b.y; }
};

// ---- Lines with a number and a CRC: "N12 G1 X3.50 Y0.07*1c291ca3" ------------------------------

using line = metl::fixed_string<48>;

template <typename T>
void append_number(line& to, T value) {
  std::array<char, 12> digits{};
  to.append(metl::format_int(metl::span<char>(digits), value));
}

void append_length(line& to, std::int32_t steps) {
  if (steps < 0) {
    to.push_back('-');
    steps = -steps;
  }
  append_number(to, steps / 100);
  to.push_back('.');
  to.push_back(static_cast<char>('0' + steps / 10 % 10));
  to.push_back(static_cast<char>('0' + steps % 10));
}

void finish_line(line& l) {
  const std::uint32_t sum = metl::crc32(l.data(), l.size());
  std::array<char, 8> digits{};
  l.push_back('*');
  l.append(metl::format_hex(metl::span<char>(digits), sum));
}

enum class trouble { checksum, syntax };

struct argument {
  char letter;
  std::int32_t value;  // lengths in steps, everything else as it is
};

// A line without its checksum: up to six letters with a number each.
struct command {
  std::array<argument, 6> arguments{};
  std::size_t count = 0;

  bool has(char letter) const {
    return std::any_of(
        arguments.begin(), arguments.begin() + count, [&](const argument& a) { return a.letter == letter; });
  }
  std::int32_t get(char letter) const {
    for (std::size_t i = 0; i < count; ++i) {
      if (arguments[i].letter == letter) {
        return arguments[i].value;
      }
    }
    return 0;
  }
};

metl::expected<command, trouble> parse_line(metl::span<const char> text) {
  std::size_t star = text.size();
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '*') {
      star = i;
    }
  }
  if (star == text.size()) {
    return metl::unexpected(trouble::checksum);
  }
  const auto sum = metl::try_parse_hex<std::uint32_t>(text.subspan(star + 1));
  if (!sum || !sum->tail.empty() || sum->value != metl::crc32(text.data(), star)) {
    return metl::unexpected(trouble::checksum);
  }

  command c;
  metl::span<const char> rest = text.first(star);
  while (!rest.empty()) {
    if (rest[0] == ' ') {
      rest = rest.subspan(1);
      continue;
    }
    if (c.count == c.arguments.size() || rest[0] < 'A' || rest[0] > 'Z') {
      return metl::unexpected(trouble::syntax);
    }
    argument a{rest[0], 0};
    rest = rest.subspan(1);
    const bool negative = !rest.empty() && rest[0] == '-';
    const auto whole = metl::try_parse_int<std::int32_t>(rest);
    if (!whole) {
      return metl::unexpected(trouble::syntax);
    }
    a.value = whole->value;
    rest = whole->tail;
    if (a.letter == 'X' || a.letter == 'Y') {
      if (rest.size() < 3 || rest[0] != '.') {
        return metl::unexpected(trouble::syntax);
      }
      const auto part = metl::try_parse_uint<std::uint8_t>(rest.subspan(1, 2));
      if (!part || !part->tail.empty() || a.value > 100000 || a.value < -100000) {
        return metl::unexpected(trouble::syntax);
      }
      // "-0.07": the sign is lost in the whole part.
      a.value = a.value * 100 + (negative ? -part->value : part->value);
      rest = rest.subspan(3);
    }
    c.arguments[c.count++] = a;
  }
  return c;
}

// ---- The cable: what is on its way, and the two interrupts at its ends ---------------------------

constexpr unsigned kStopButton = 0;
constexpr unsigned kStepTimer = 1;
constexpr unsigned kUart = 2;

metl::spsc_queue<char, 256> g_cable;  // PC -> printer
metl::spsc_byte_ring<64> g_rx;        // UART interrupt -> main loop
volatile std::uint32_t g_rx_overruns = 0;
metl::fixed_queue<line, 8> g_replies;  // printer -> PC

void on_uart() {
  char c = 0;
  // A UART has a small buffer. What does not fit in the ring is lost.
  for (int i = 0; i < 16 && g_cable.try_pop(c); ++i) {
    const auto region = g_rx.writable_span();
    if (region.empty()) {
      g_rx_overruns = g_rx_overruns + 1;
      continue;
    }
    region[0] = static_cast<std::byte>(c);
    g_rx.commit_write(1);
  }
}

// ---- Motion: one move at a time in the interrupt -------------------------------------------------------

// The step interrupt comes while a move is copied into the queue.
bool g_step_in_copy = false;
struct interrupted_copy {
  interrupted_copy() = default;
  interrupted_copy(const interrupted_copy& /*from*/) noexcept {
    if (g_step_in_copy) {
      g_step_in_copy = false;
      board::raise(kStepTimer);
    }
  }
  interrupted_copy& operator=(const interrupted_copy&) = default;
};

struct move {
  interrupted_copy first;         // copied before the rest
  point by;                       // steps
  std::uint32_t limit = 0;        // the fastest that its first corner may be taken, squared
  std::uint32_t entry = 0;        // the speed at its start, squared
  std::uint32_t exit = 0;         // and at its end
  std::uint32_t length() const {  // steps of the longer axis
    return static_cast<std::uint32_t>(std::max(std::abs(by.x), std::abs(by.y)));
  }
};

metl::spsc_queue<move, 4> g_moves;  // main loop -> step interrupt
volatile bool g_stopped = false;
volatile std::uint32_t g_moves_done = 0;

// The motors. Only the step interrupt writes them.
volatile std::int32_t g_motor_x = 0;
volatile std::int32_t g_motor_y = 0;

// Bresenham's line: the longer axis steps each time.
struct stepper {
  move current;
  std::uint32_t length = 0;
  std::uint32_t left = 0;
  std::uint32_t error_x = 0;
  std::uint32_t error_y = 0;
};
stepper g_stepper;

void on_step() {
  stepper& s = g_stepper;
  if (g_stopped) {
    return;
  }
  if (s.left == 0) {
    if (!g_moves.try_pop(s.current)) {
      return;
    }
    s.length = s.left = s.current.length();
    s.error_x = s.error_y = s.length / 2;
  }
  const std::uint32_t length = s.length;
  const auto step_axis = [length](std::int32_t by, std::uint32_t& error, volatile std::int32_t& motor) {
    error += static_cast<std::uint32_t>(std::abs(by));
    if (error >= length) {
      error -= length;
      motor = motor + (by < 0 ? -1 : 1);
    }
  };
  step_axis(s.current.by.x, s.error_x, g_motor_x);
  step_axis(s.current.by.y, s.error_y, g_motor_y);
  if (--s.left == 0) {
    g_moves_done = g_moves_done + 1;
  }
}

void on_stop_button() {
  g_stopped = true;
}

// The moves that are not with the interrupt yet, and how fast each may begin and end.
class planner {
 public:
  static constexpr std::uint32_t kTopSpeed = 40000;  // squared, as all speeds here
  static constexpr std::uint32_t kGain = 400;        // what one step can add or brake

  bool full() const { return moves_.full(); }
  bool idle() const { return moves_.empty() && g_moves_done == handed_over_; }
  point target() const { return target_; }
  std::uint32_t fast_corners = 0;  // that look-ahead did something
  std::uint32_t ran_empty = 0;

  bool add(point to) {
    const move m = make(target_, to, moves_.empty() ? last_direction_ : moves_.back().by);
    if (m.length() == 0) {
      return true;
    }
    if (!moves_.try_push_back(m)) {
      return false;
    }
    target_ = to;
    plan();
    return true;
  }

  // Before everything that waits: there and back again.
  bool park(point at) {
    // The interrupt's last move may end at speed, for the corner that was planned after it.
    // Then this must wait: another corner could be too sharp for that speed.
    if (moves_.capacity() - moves_.size() < 2 || locked_ != 0) {
      return false;
    }
    const point from = handed_target_;
    move there = make(from, at, last_direction_);
    move back = make(at, from, there.by);
    if (there.length() == 0) {
      return true;
    }
    // The corner that comes next was planned for another direction.
    if (!moves_.empty()) {
      moves_.front().limit = corner_limit(back.by, moves_.front().by);
    }
    CHECK(moves_.try_push_front(back));
    CHECK(moves_.try_push_front(there));
    plan();
    return true;
  }

  void feed_interrupt() {
    while (!moves_.empty() && !g_moves.full()) {
      const move m = moves_.front();
      moves_.pop_front();
      check_speeds(m);
      last_direction_ = m.by;
      handed_target_ = point{handed_target_.x + m.by.x, handed_target_.y + m.by.y};
      locked_ = m.exit;
      fast_corners += m.entry != 0 ? 1 : 0;
      ran_empty += moves_.empty() ? 1u : 0u;
      ++handed_over_;
      g_step_in_copy = handed_over_ % 3 == 0;
      CHECK(g_moves.try_push(m));
      CHECK(!g_step_in_copy);
    }
  }

  // After the stop button: the head is where the motors are, and nothing is planned.
  void start_again(point at) {
    moves_.clear();
    target_ = handed_target_ = at;
    last_direction_ = point{};
    locked_ = 0;
    handed_over_ = g_moves_done;
  }

 private:
  static std::uint32_t corner_limit(point before, point after) {
    const std::int64_t along = std::int64_t{before.x} * after.x + std::int64_t{before.y} * after.y;
    if (along <= 0) {
      return 0;  // a right angle or more: stop
    }
    const std::int64_t across = std::int64_t{before.x} * after.y - std::int64_t{before.y} * after.x;
    return across == 0 ? kTopSpeed : kTopSpeed / 4;
  }

  static move make(point from, point to, point before) {
    move m;
    m.by = point{to.x - from.x, to.y - from.y};
    m.limit = corner_limit(before, m.by);
    return m;
  }

  static std::uint32_t reachable(std::uint32_t speed, const move& m) {
    return std::min(kTopSpeed, speed + kGain * std::min<std::uint32_t>(m.length(), 100));
  }

  // From the last move, which ends at rest, back to the first: no move may begin faster
  // than it can brake. Then forward: nor faster than it can get.
  void plan() {
    std::uint32_t after = 0;
    for (std::size_t i = moves_.size(); i-- > 0;) {
      moves_[i].exit = after;
      after = moves_[i].entry = std::min(moves_[i].limit, reachable(after, moves_[i]));
    }
    // What the interrupt has already will end at this speed, whatever comes now.
    std::uint32_t before = locked_;
    for (std::size_t i = 0; i < moves_.size(); ++i) {
      moves_[i].entry = before;
      before = moves_[i].exit = std::min(moves_[i].exit, reachable(before, moves_[i]));
    }
  }

  void check_speeds(const move& m) const {
    CHECK_EQ(m.entry, locked_);
    CHECK(m.entry <= corner_limit(last_direction_, m.by));
    CHECK(m.exit <= reachable(m.entry, m));
    CHECK(m.entry <= reachable(m.exit, m));
    if (moves_.empty()) {
      CHECK_EQ(m.exit, 0u);  // nothing follows: it must end at rest
    }
  }

  metl::fixed_deque<move, 16> moves_;
  point target_;         // the end of the last move
  point handed_target_;  // the end of the last one that the interrupt got
  point last_direction_;
  std::uint32_t locked_ = 0;
  std::uint32_t handed_over_ = 0;
};

// ---- The printer ----------------------------------------------------------------------------------

constexpr std::size_t kMacros = 6;
constexpr std::size_t kDepth = 4;
constexpr std::size_t kStepsInMacro = 5;

// A step of a macro: a move from where the head is, or a call of another macro.
struct macro_step {
  point by;
  std::int32_t call = -1;
};

struct macro {
  macro_step* steps = nullptr;
  std::size_t count = 0;
};

class printer {
 public:
  std::uint32_t asked_again = 0;
  std::uint32_t repeated = 0;
  std::uint32_t too_long = 0;
  std::uint32_t too_deep = 0;
  std::uint32_t pauses = 0;
  std::uint32_t macros_refused = 0;
  planner motion;

  void run() {
    read_lines();
    run_macros();
    if (pause_wanted_ && motion.park(point{0, 0})) {
      pause_wanted_ = false;
      ++pauses;
    }
    motion.feed_interrupt();
  }

  void pause() { pause_wanted_ = true; }
  bool idle() const { return calls_.empty() && !waiting_ && motion.idle() && !pause_wanted_; }

  void start_again() {
    move m;
    while (g_moves.try_pop(m)) {
    }
    g_stepper.left = 0;
    calls_.clear();
    waiting_ = false;
    pause_wanted_ = false;
    motion.start_again(point{g_motor_x, g_motor_y});
  }

 private:
  void read_lines() {
    while (!waiting_ && calls_.empty()) {  // one line at a time: the PC waits for its answer
      const auto bytes = g_rx.readable_span();
      if (bytes.empty()) {
        return;
      }
      const char c = static_cast<char>(bytes[0]);
      g_rx.consume(1);
      if (c != '\n') {
        overlong_ = !text_.try_push_back(c) || overlong_;
        continue;
      }
      if (overlong_) {
        ++too_long;
        ask_again();
      } else if (!text_.empty()) {
        remove_leading_blanks();
        accept(parse_line(text_.as_span()));
      }
      text_.clear();
      overlong_ = false;
    }
    if (waiting_) {
      perform(pending_);
    }
  }

  void remove_leading_blanks() {
    metl::span<const char> rest = text_.as_span();
    while (!rest.empty() && rest[0] == ' ') {
      rest = rest.subspan(1);
    }
    if (rest.size() != text_.size()) {
      const std::uint32_t sum = metl::crc32(rest.data(), rest.size());
      text_.clear();
      text_.append(rest);  // which are its own bytes
      CHECK_EQ(metl::crc32(text_.data(), text_.size()), sum);
    }
  }

  void accept(const metl::expected<command, trouble>& c) {
    if (!c || !c->has('N') || c->get('N') > expected_line_) {
      ask_again();
    } else if (c->get('N') < expected_line_) {
      ++repeated;  // the answer was lost
      reply("ok ", c->get('N'));
    } else {
      perform(*c);
    }
  }

  // Does what the line says, or keeps it for later when there is no room.
  void perform(const command& c) {
    waiting_ = false;
    if (c.has('G')) {
      if (!motion.add(point{c.get('X'), c.get('Y')})) {
        pending_ = c;
        waiting_ = true;
        return;
      }
    } else if (c.get('M') == 98) {  // call a macro
      call(c.get('P'));
    } else if (c.get('M') == 28) {  // a new job: forget the macros
      storage_.reset();
      macros_ = {};
    } else if (c.get('M') == 29) {  // a macro of S steps follows
      const auto index = static_cast<std::size_t>(c.get('P'));
      const auto steps = static_cast<std::size_t>(c.get('S'));
      macro_step* room = index < kMacros ? storage_.try_allocate_n<macro_step>(steps) : nullptr;
      macros_refused += room == nullptr ? 1u : 0u;  // then the old one stays
      if (room != nullptr) {
        for (std::size_t i = 0; i < steps; ++i) {
          ::new (static_cast<void*>(room + i)) macro_step{};
        }
        macros_[index] = macro{room, steps};
      }
    } else if (c.get('M') == 30) {  // step S of macro P
      macro_step& s = macros_[static_cast<std::size_t>(c.get('P'))].steps[c.get('S')];
      s.by = point{c.get('X'), c.get('Y')};
      s.call = c.has('C') ? c.get('C') : -1;
    }
    reply("ok ", expected_line_);
    ++expected_line_;
  }

  void call(std::int32_t index) {
    if (!calls_.try_push(running{index, 0})) {
      ++too_deep;  // left out, and the macro that called goes on
    }
  }

  void run_macros() {
    while (!calls_.empty()) {
      running& r = calls_.top();
      const macro& m = macros_[static_cast<std::size_t>(r.index)];
      if (r.next == m.count) {
        calls_.pop();
        continue;
      }
      const macro_step& s = m.steps[r.next];
      if (s.call >= 0) {
        ++r.next;
        call(s.call);
        continue;
      }
      const point from = motion.target();
      if (!motion.add(point{from.x + s.by.x, from.y + s.by.y})) {
        return;  // no room now; the same step again next time
      }
      ++r.next;
    }
  }

  void ask_again() {
    ++asked_again;
    reply("rs ", expected_line_);
  }

  void reply(const char* word, std::int32_t number) {
    line l;
    l.append(word);
    append_number(l, number);
    finish_line(l);
    static_cast<void>(g_replies.try_push(l));  // the PC asks again if it hears nothing
  }

  struct running {
    std::int32_t index;
    std::size_t next;
  };

  line text_;
  bool overlong_ = false;
  std::int32_t expected_line_ = 1;
  command pending_;
  bool waiting_ = false;
  bool pause_wanted_ = false;
  metl::monotonic_buffer<kMacros * kStepsInMacro * sizeof(macro_step)>
      storage_;  // for a full set, to the byte
  std::array<macro, kMacros> macros_{};
  metl::fixed_stack<running, kDepth> calls_;
};

// ---- The model: the PC, its cable, and the people around the printer ----------------------------------

class pc {
 public:
  explicit pc(std::uint32_t seed) : dice_(seed) {}

  std::uint32_t stops = 0;
  std::uint32_t lines = 0;

  bool print(printer& p, int jobs) {
    for (int job = 0; job < jobs; ++job) {
      if (!send_macros(p) || !send_moves(p)) {
        return false;
      }
    }
    return true;
  }

 private:
  static constexpr std::int32_t kSteps = static_cast<std::int32_t>(kStepsInMacro);

  bool send_macros(printer& p) {
    line l = begin();
    l.append(" M28");
    if (!send(p, l)) {
      return false;
    }
    // So many steps that their size in bytes does not fit 32 bits: 8 are left of it.
    const std::uint32_t refused = p.macros_refused;
    l = begin();
    l.append(" M29 P0 S357913942");
    if (!send(p, l)) {
      return false;
    }
    CHECK_EQ(p.macros_refused, refused + 1);
    for (std::int32_t m = 0; m < static_cast<std::int32_t>(kMacros); ++m) {
      l = begin();
      l.append(" M29 P");
      append_number(l, m);
      l.append(" S");
      append_number(l, kSteps);
      if (!send(p, l)) {
        return false;
      }
      for (std::int32_t s = 0; s < kSteps; ++s) {
        macro_step& step = macros_[static_cast<std::size_t>(m)][static_cast<std::size_t>(s)];
        step = macro_step{};
        l = begin();
        l.append(" M30 P");
        append_number(l, m);
        l.append(" S");
        append_number(l, s);
        // Only a macro with a smaller number, so that no call goes round in circles. The
        // longest chain is 6, and the printer allows 4.
        if (m > 0 && (s == 2 || dice_.percent(20))) {
          step.call = s == 2 ? m - 1 : static_cast<std::int32_t>(dice_.below(static_cast<std::uint32_t>(m)));
          l.append(" C");
          append_number(l, step.call);
        } else {
          step.by = point{small(), small()};
          append_point(l, step.by);
        }
        if (!send(p, l)) {
          return false;
        }
      }
    }
    return true;
  }

  bool send_moves(printer& p) {
    for (int i = 0; i < 60; ++i) {
      line l = begin();
      if (dice_.percent(8)) {
        const auto m = static_cast<std::int32_t>(dice_.below(kMacros));
        l.append(" M98 P");
        append_number(l, m);
        if (!send(p, l)) {
          return false;
        }
        want_ = after_macro(m, want_, 1);
      } else {
        // Often straight on, as a real print does: there look-ahead pays.
        if (!dice_.percent(60)) {
          direction_ = point{small(), small()};
        }
        const point to{want_.x + direction_.x, want_.y + direction_.y};
        l.append(" G1");
        append_point(l, to);
        if (!send(p, l)) {
          return false;
        }
        want_ = to;
      }
      if (dice_.percent(3)) {
        p.pause();
      }
      if (dice_.percent(10) && !wait_until_there(p)) {
        return false;  // a slow PC: the queue runs empty
      }
      if (dice_.percent(2)) {
        hit_stop(p);
      }
    }
    return wait_until_there(p);
  }

  std::int32_t small() { return static_cast<std::int32_t>(dice_.below(61)) - 30; }

  point after_macro(std::int32_t m, point at, std::size_t depth) const {
    if (depth > kDepth) {
      return at;
    }
    for (const macro_step& s : macros_[static_cast<std::size_t>(m)]) {
      at = s.call >= 0 ? after_macro(s.call, at, depth + 1) : point{at.x + s.by.x, at.y + s.by.y};
    }
    return at;
  }

  line begin() {
    line l;
    l.push_back('N');
    append_number(l, ++number_);
    return l;
  }

  static void append_point(line& l, point p) {
    l.append(" X");
    append_length(l, p.x);
    l.append(" Y");
    append_length(l, p.y);
  }

  // Until the printer has answered this line.
  bool send(printer& p, line l) {
    finish_line(l);
    ++lines;
    for (int tries = 0; tries < 200; ++tries) {
      put_on_cable(l);
      for (int wait = 0; wait < 400; ++wait) {
        turn(p);
        std::int32_t answered = 0;
        const char kind = hear(answered);
        if (kind == 'o' && answered == number_) {
          return true;
        }
        if (kind == 'r') {
          CHECK(answered == number_ || answered == number_ + 1);
          if (answered == number_ + 1) {
            return true;  // it asks for the next one, so it has this one
          }
          break;
        }
      }
    }
    return false;
  }

  void put_on_cable(const line& l) {
    const bool noisy = dice_.percent(30);
    if (dice_.percent(3)) {
      for (int i = 0; i < 70; ++i) {
        put('Q');  // something else on the line, longer than the printer's buffer
      }
      put(dice_.percent(50) ? '\n' : 'Q');
    }
    for (std::uint32_t blanks = dice_.percent(10) ? 1 + dice_.below(2) : 0; blanks > 0; --blanks) {
      put(' ');
    }
    for (const char c : l) {
      if (noisy && dice_.percent(4)) {
        switch (dice_.below(3)) {
          case 0:
            break;  // lost
          case 1:
            put(static_cast<char>(c ^ (1 << dice_.below(7))));
            break;
          default:
            put(c);
            put(c);
        }
      } else {
        put(c);
      }
    }
    if (!noisy || !dice_.percent(5)) {
      put('\n');  // or the next line runs into this one
    }
  }

  void put(char c) { static_cast<void>(g_cable.try_push(c)); }

  // A moment passes: bytes arrive, the motors step, the printer's main loop goes round.
  void turn(printer& p) {
    board::raise(kUart);
    for (std::uint32_t i = dice_.below(6); i-- > 0;) {
      board::raise(kStepTimer);
    }
    if (!dice_.percent(20)) {  // or its main loop is late
      p.run();
    }
  }

  // The first letter of a good answer, or 0.
  char hear(std::int32_t& number) {
    if (g_replies.empty()) {
      return 0;
    }
    line l = g_replies.front();
    g_replies.pop();
    if (dice_.percent(5)) {
      return 0;
    }
    if (dice_.percent(5)) {
      l[dice_.below(static_cast<std::uint32_t>(l.size()))] ^= 4;
    }
    const metl::span<const char> text = static_cast<const line&>(l).as_span();
    std::size_t star = 0;
    while (star < text.size() && text[star] != '*') {
      ++star;
    }
    if (star == text.size()) {
      return 0;
    }
    const auto sum = metl::try_parse_hex<std::uint32_t>(text.subspan(star + 1));
    if (!sum || !sum->tail.empty() || sum->value != metl::crc32(text.data(), star)) {
      return 0;
    }
    const auto n = metl::try_parse_int<std::int32_t>(text.subspan(3));
    CHECK(n.has_value());
    number = n ? n->value : 0;
    return text[0];
  }

  bool wait_until_there(printer& p) {
    for (std::uint32_t i = 0; i < 100000; ++i) {
      if (p.idle()) {
        const point at{g_motor_x, g_motor_y};
        CHECK_EQ(at.x, want_.x);
        CHECK_EQ(at.y, want_.y);
        return true;
      }
      turn(p);
    }
    return false;
  }

  void hit_stop(printer& p) {
    for (std::uint32_t i = dice_.below(8); i-- > 0;) {
      turn(p);
    }
    board::raise(kStopButton);
    const point at{g_motor_x, g_motor_y};
    for (int i = 0; i < 50; ++i) {
      turn(p);
    }
    CHECK((at == point{g_motor_x, g_motor_y}));  // not one more step
    ++stops;

    // Someone looks at the printer and lets it go on from where it is.
    p.start_again();
    CHECK((p.motion.target() == at));
    want_ = at;
    g_stopped = false;
  }

  dice dice_;
  std::int32_t number_ = 0;
  point want_;
  point direction_{10, 0};
  std::array<std::array<macro_step, kSteps>, kMacros> macros_{};
};

printer g_printer;

}  // namespace

int main() {
  const auto seed = static_cast<std::uint32_t>(METL_SCENARIO_SEED);
  std::printf("printer_test: seed %lu\n", static_cast<unsigned long>(seed));
  board::start({&on_stop_button, &on_step, &on_uart}, (1u << kStepTimer) | (1u << kUart));

  pc host(seed);
  printer& p = g_printer;
  CHECK(host.print(p, 10));
  board::stop();

  // Each kind of trouble happened, or the checks above mean little.
  CHECK(p.asked_again > 20u);
  CHECK(p.repeated > 5u);
  CHECK(p.too_long > 0u);
  CHECK(p.too_deep > 0u);
  CHECK(p.pauses > 0u);
  CHECK(p.motion.fast_corners > 50u);
  CHECK(p.motion.ran_empty > 10u);
  CHECK(host.stops > 0u);

  std::printf(
      "  %lu lines; asked again %lu, repeated %lu, too long %lu, too deep %lu, pauses %lu, stops %lu, "
      "fast corners %lu, ran empty %lu, overruns %lu\n",
      static_cast<unsigned long>(host.lines),
      static_cast<unsigned long>(p.asked_again),
      static_cast<unsigned long>(p.repeated),
      static_cast<unsigned long>(p.too_long),
      static_cast<unsigned long>(p.too_deep),
      static_cast<unsigned long>(p.pauses),
      static_cast<unsigned long>(host.stops),
      static_cast<unsigned long>(p.motion.fast_corners),
      static_cast<unsigned long>(p.motion.ran_empty),
      static_cast<unsigned long>(g_rx_overruns));
  return metl_test::exit_code();
}
