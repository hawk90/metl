// The controller of four doors with card readers.
//
//   readers     -> interrupt per bit -> 26-bit frames -> who is it, may they, now?
//   one keypad  -> the same line, 8 bits for a key ---> and do they know the code?
//   fire signal -> interrupt: every door is free at once
//   main loop: one task for each door in use, timers, events to log, siren and display,
//              and the list of cards, which the office changes all the time
//
// What goes wrong: a bit of a card is damaged; a reader is unplugged in the middle of a
// card; a card is read twice; a door is held open, or forced; the lists are full; the fire
// signal comes in the middle of a change to the card list, or while a door is locked
// again; a code is wrong, not finished, or typed while the office takes the card away.
//
// The model knows every card, every right and every door. After each millisecond it
// compares each lock, buzzer and siren, and in the end the number of events of each kind.

#include "board.hpp"
#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>

#include <metl/coro/scheduler.hpp>
#include <metl/delegate.hpp>
#include <metl/event_dispatcher.hpp>
#include <metl/fixed_function.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/flat_map.hpp>
#include <metl/flat_set.hpp>
#include <metl/function_ref.hpp>
#include <metl/intrusive_forward_list.hpp>
#include <metl/intrusive_list.hpp>
#include <metl/lock.hpp>

namespace {

constexpr unsigned kFire = 0;
constexpr unsigned kBit = 1;
constexpr unsigned kTick = 2;

constexpr std::size_t kDoors = 4;
constexpr std::uint32_t kAllDoors = (1u << kDoors) - 1;

dice g_dice(static_cast<std::uint32_t>(METL_SCENARIO_SEED));  // main loop only

// ---- Lines and interrupts ---------------------------------------------------------------------------

volatile std::uint32_t g_ms = 0;
volatile bool g_fire_line = false;
volatile bool g_fire = false;
volatile std::uint32_t g_free = 0;  // a bit for each door that is not locked

void on_fire() {
  if (g_fire_line && !g_fire) {
    g_fire = true;
    g_free = kAllDoors;
  }
}

// The fire signal comes just before a door is locked, or in the middle of it.
enum class moment { none, before, inside };
moment g_fire_when_locking = moment::none;

void worst_moment(moment here) {
  if (g_fire_when_locking == here) {
    g_fire_when_locking = moment::none;
    g_fire_line = true;
    board::raise(kFire);
  }
}

void set_free(std::size_t door, bool free) {
  if (!free) {
    worst_moment(moment::before);
  }
  const metl::scoped_lock<board::lock> masked;
  if (!g_fire) {
    if (!free) {
      worst_moment(moment::inside);
    }
    g_free = free ? g_free | (1u << door) : g_free & ~(1u << door);
  }
}

constexpr int kFrameBits = 26;
constexpr int kKeyBits = 8;  // the key, and before it the same bits inverted
constexpr std::uint32_t kClearKey = 11;

constexpr bool is_key(std::uint32_t bits, int count) {
  return count == kKeyBits && ((bits >> 4 ^ bits) & 0xFu) == 0xFu;
}

struct frame {
  volatile std::uint32_t bits = 0;
  volatile int count = 0;
  volatile std::uint32_t last = 0;
};
std::array<frame, kDoors> g_frames;
volatile std::size_t g_line_reader = 0;
volatile std::uint32_t g_line_bit = 0;

void on_bit() {
  frame& f = g_frames[g_line_reader];
  if (f.count < kFrameBits) {
    f.bits = (f.bits << 1) | g_line_bit;
    f.count = f.count + 1;
    f.last = g_ms;
  }
}

void on_tick() {
  g_ms = g_ms + 1;
}

// A parity bit over each half, as the readers send it.
constexpr std::uint32_t parity(std::uint32_t v) {
  std::uint32_t p = 0;
  for (; v != 0; v &= v - 1) {
    p ^= 1u;
  }
  return p;
}
constexpr std::uint32_t encode(std::uint32_t card) {
  return parity(card >> 12) << 25 | card << 1 | (parity(card & 0xFFFu) ^ 1u);
}

// ---- Cards --------------------------------------------------------------------------------------------

struct rights {
  std::uint8_t doors;
  std::uint8_t group;
  std::uint16_t code;  // four digits
};

// The fire signal comes while the list is searched or changed.
bool g_fire_in_compare = false;

struct by_number {
  bool operator()(std::uint32_t a, std::uint32_t b) const {
    if (g_fire_in_compare) {
      g_fire_in_compare = false;
      g_fire_line = true;
      board::raise(kFire);
      CHECK_EQ(g_free, kAllDoors);  // free when the interrupt returns
    }
    return a < b;
  }
};

class card_list {
 public:
  bool add(std::uint32_t card, rights r) {
    if (rights* const known = cards_.find_value(card)) {
      *known = r;
      return true;
    }
    if (cards_.full()) {
      return false;
    }
    return cards_.try_emplace(card, r).second;
  }
  bool remove(std::uint32_t card) { return cards_.erase(card); }
  bool block(std::uint32_t card) { return blocked_.contains(card) || blocked_.try_emplace(card).second; }
  bool unblock(std::uint32_t card) { return blocked_.erase(card); }
  bool is_blocked(std::uint32_t card) const { return blocked_.contains(card); }
  const rights* find(std::uint32_t card) const { return cards_.find_value(card); }
  std::size_t size() const { return cards_.size(); }

  // In the order of the numbers.
  void visit(metl::function_ref<void(std::uint32_t, rights)> each) const {
    for (const auto& entry : cards_) {
      each(entry.key, entry.value);
    }
  }

  std::size_t remove_if(metl::function_ref<bool(std::uint32_t, rights)> gone) {
    std::size_t removed = 0;
    for (auto it = cards_.begin(); it != cards_.end();) {
      if (gone(it->key, it->value)) {
        it = cards_.erase(it);
        ++removed;
      } else {
        ++it;
      }
    }
    return removed;
  }

 private:
  metl::flat_map<std::uint32_t, rights, 48, by_number> cards_;
  metl::flat_set<std::uint32_t, 10, by_number> blocked_;
};

// ---- Timers
// -------------------------------------------------------------------------------------------------

struct timer : metl::forward_list_hook<> {
  std::uint32_t due = 0;
  metl::fixed_function<void(), 24> call;
};

class timers {
 public:
  timers() {
    for (timer& t : all_) {
      idle_.push_front(t);
    }
  }
  template <typename F>
  void after(std::uint32_t ms, F call) {
    CHECK(!idle_.empty());
    timer& t = idle_.front();
    idle_.pop_front();
    t.due = g_ms + ms;
    t.call = std::move(call);
    auto place = waiting_.before_begin();
    for (auto next = waiting_.begin(); next != waiting_.end() && next->due <= t.due; ++next) {
      place = next;
    }
    (void)waiting_.insert_after(place, t);
  }
  void run() {
    while (!waiting_.empty() && waiting_.front().due <= g_ms) {
      timer& t = waiting_.front();
      waiting_.pop_front();
      const auto call = std::move(t.call);
      idle_.push_front(t);  // free before the call, which may start another one
      call();
    }
  }

 private:
  std::array<timer, 24> all_;
  metl::intrusive_forward_list<timer> idle_;
  metl::intrusive_forward_list<timer> waiting_;  // the next one first
};

// ---- Events
// -------------------------------------------------------------------------------------------------------

enum class what : std::uint8_t {
  granted,
  denied,
  blocked,
  repeated,
  damaged,
  asked,
  wrong_code,
  held,
  forced,
  fire,
  count
};
constexpr auto kKinds = static_cast<std::size_t>(what::count);

struct event {
  what kind;
  std::uint8_t door;
};
using counters = std::array<std::uint32_t, kKinds>;
using listener = metl::delegate<void(const event&)>;
using events = metl::event_dispatcher<void(const event&), 6>;

counters g_shown{};
void display(const event& e) {
  ++g_shown[static_cast<std::size_t>(e.kind)];
}

// ---- The controller
// ------------------------------------------------------------------------------------------------

constexpr std::uint32_t kFreeFor = 3000;
constexpr std::uint32_t kHeldAfter = 5000;
constexpr std::uint32_t kSameCard = 1500;
constexpr std::uint32_t kSirenFor = 2000;
constexpr std::uint32_t kFrameEnds = 50;
constexpr std::uint32_t kShortBuzz = 100;
constexpr std::uint32_t kLongBuzz = 400;
constexpr std::size_t kKeypadDoor = kDoors - 1;
constexpr std::uint32_t kCodeWithin = 8000;
constexpr int kWrongCodes = 3;
constexpr std::uint32_t kKeypadRests = 20000;

class controller {
 public:
  card_list cards;
  events on_event;
  counters logged{};
  std::array<bool, kDoors> buzzer{};
  std::array<bool, kDoors> sensor{};  // true: this door is open
  bool siren = false;
  std::uint32_t visits_ended_by_fire = 0;
  std::uint32_t seen_by_guard = 0;

  controller() {
    for (use& u : uses_) {
      recent_.push_back(u);
    }
    for (std::size_t d = 0; d < kDoors; ++d) {
      doors_[d].self = this;
      doors_[d].index = d;
    }
    guard_id_ = on_event.subscribe(listener::bind<controller, &controller::wake_guard>(*this));
    siren_id_ = on_event.subscribe(listener::bind<controller, &controller::sound_siren>(*this));
    static_cast<void>(on_event.subscribe(listener::bind<controller, &controller::log>(*this)));
    static_cast<void>(on_event.subscribe(listener::from_function<&display>()));
  }
  controller(const controller&) = delete;
  controller& operator=(const controller&) = delete;

  void run() {
    timers_.run();
    if (g_fire != was_fire_) {
      was_fire_ = g_fire;
      if (was_fire_) {
        for (door& d : doors_) {
          visits_ended_by_fire += tasks_.detach_raw(&d) ? 1u : 0u;
          d.next = false;
        }
        keypad_.waiting = false;
        send(what::fire, 0);
      }
    }
    keypad_.waiting = keypad_.waiting && g_ms < keypad_.until;
    for (std::size_t d = 0; d < kDoors; ++d) {
      watch(d);
      read(d);
    }
    static_cast<void>(tasks_.run_once());
  }

  void end_fire() {
    const metl::scoped_lock<board::lock> masked;
    g_fire_line = false;
    g_fire = false;
    g_free = 0;
  }

  std::size_t busy_doors() const { return tasks_.size(); }

 private:
  struct door {
    controller* self = nullptr;
    std::size_t index = 0;
    bool open = false;
    bool reported = false;
    bool next = false;  // someone else may enter when this visitor is through
    std::uint32_t since = 0;
  };
  struct use : metl::list_hook<> {
    std::uint32_t card = 0xFFFFFFFFu;
    std::size_t door = 0;
    std::uint32_t at = 0;
  };

  void send(what kind, std::size_t d) { on_event.dispatch(event{kind, static_cast<std::uint8_t>(d)}); }

  void log(const event& e) { ++logged[static_cast<std::size_t>(e.kind)]; }

  // Once it sounds it needs no more events, until it is quiet again.
  void sound_siren(const event& e) {
    if (e.kind != what::forced && e.kind != what::fire) {
      return;
    }
    siren = true;
    CHECK(on_event.unsubscribe(siren_id_));
    timers_.after(kSirenFor, [this] {
      siren = false;
      siren_id_ = on_event.subscribe(listener::bind<controller, &controller::sound_siren>(*this));
    });
  }

  // The guard's screen is dark until something happens, and shows what comes after that.
  void wake_guard(const event& e) {
    if (e.kind == what::forced || e.kind == what::fire) {
      static_cast<void>(on_event.subscribe(listener::bind<controller, &controller::show_guard>(*this)));
      CHECK(on_event.unsubscribe(guard_id_));
    }
  }
  void show_guard(const event&) { ++seen_by_guard; }

  void buzz(std::size_t d, std::uint32_t ms) {
    buzzer[d] = true;
    const std::uint32_t mine = ++buzzes_[d];
    timers_.after(ms, [this, d, mine] {
      if (buzzes_[d] == mine) {
        buzzer[d] = false;
      }
    });
  }

  // A door that opens without a visitor.
  void watch(std::size_t d) {
    if (sensor[d] && !was_open_[d] && !g_fire && !tasks_.is_attached_raw(&doors_[d])) {
      send(what::forced, d);
    }
    was_open_[d] = sensor[d];
  }

  void read(std::size_t d) {
    frame& f = g_frames[d];
    std::uint32_t bits = 0;
    int count = 0;
    {
      const metl::scoped_lock<board::lock> masked;
      count = f.count;
      if (count != kFrameBits && (count == 0 || g_ms - f.last < kFrameEnds)) {
        return;
      }
      bits = f.bits;
      f.count = 0;
      f.bits = 0;
    }
    if (g_fire) {
      return;
    }
    if (count != kFrameBits) {  // a key, or a reader that was unplugged in the middle
      if (d == kKeypadDoor && is_key(bits, count)) {
        key(bits & 0xFu);
      }
      return;
    }
    const std::uint32_t card = bits >> 1 & 0xFFFFFFu;
    if (encode(card) != bits) {
      send(what::damaged, d);
    } else {
      decide(d, card);
    }
  }

  void decide(std::size_t d, std::uint32_t card) {
    if (!remember(d, card)) {
      send(what::repeated, d);
      return;
    }
    what answer = judge(d, card);
    if (d == kKeypadDoor) {
      keypad_.waiting = false;
      if (answer == what::granted) {
        answer = g_ms < keypad_.rests_until ? what::denied : what::asked;
      }
      if (answer == what::asked) {
        keypad_.waiting = true;
        keypad_.card = card;
        keypad_.until = g_ms + kCodeWithin;
        keypad_.digits.clear();
      }
    }
    say(d, answer);
  }

  what judge(std::size_t d, std::uint32_t card) const {
    const rights* const r = cards.find(card);
    if (cards.is_blocked(card)) {
      return what::blocked;
    }
    return r == nullptr || (r->doors >> d & 1u) == 0 ? what::denied : what::granted;
  }

  void say(std::size_t d, what answer) {
    if (answer == what::granted) {
      let_in(d);
    }
    send(answer, d);
    buzz(d, answer == what::granted || answer == what::asked ? kShortBuzz : kLongBuzz);
  }

  void key(std::uint32_t k) {
    if (!keypad_.waiting) {
      return;
    }
    if (k == kClearKey) {
      keypad_.digits.clear();
      return;
    }
    if (k > 9 || (keypad_.digits.push_back(static_cast<std::uint8_t>(k)), !keypad_.digits.full())) {
      return;
    }
    keypad_.waiting = false;
    // The office may have changed the list since the card was read.
    what answer = judge(kKeypadDoor, keypad_.card);
    if (answer == what::granted) {
      std::uint32_t code = 0;
      for (const std::uint8_t digit : keypad_.digits) {
        code = code * 10 + digit;
      }
      if (cards.find(keypad_.card)->code == code) {
        keypad_.wrong = 0;
      } else {
        answer = what::wrong_code;
        if (++keypad_.wrong == kWrongCodes) {
          keypad_.wrong = 0;
          keypad_.rests_until = g_ms + kKeypadRests;
        }
      }
    }
    say(kKeypadDoor, answer);
  }

  // False when this card was read at this door a moment ago.
  bool remember(std::size_t d, std::uint32_t card) {
    use* mine = &recent_.front();  // the one that nobody used for the longest time
    for (use& u : recent_) {
      if (u.card == card) {
        if (u.door == d && g_ms - u.at < kSameCard) {
          return false;
        }
        mine = &u;
        break;
      }
    }
    recent_.erase(*mine);
    mine->card = card;
    mine->door = d;
    mine->at = g_ms;
    recent_.push_back(*mine);
    return true;
  }

  void let_in(std::size_t d) {
    door& it = doors_[d];
    it.since = g_ms;
    if (!tasks_.is_attached_raw(&it)) {
      it.open = false;
      it.reported = false;
      tasks_.attach(&it, &visit);
    }
    if (!it.open) {
      set_free(d, true);
    }
    it.next = it.open;
  }

  // One visitor: the lock is free, the door opens, the door closes.
  static bool visit(void* p) noexcept {
    door& it = *static_cast<door*>(p);
    const bool open = it.self->sensor[it.index];
    if (!it.open) {
      if (open) {
        it.open = true;
        it.since = g_ms;
        set_free(it.index, false);
      } else if (g_ms - it.since >= kFreeFor) {
        set_free(it.index, false);
        return false;
      }
      return true;
    }
    if (!open) {
      if (it.next) {  // this task ends, and the same door begins a new one
        it.self->tasks_.detach_raw(p);
        it.self->let_in(it.index);
      }
      return false;
    }
    if (!it.reported && g_ms - it.since >= kHeldAfter) {
      it.reported = true;
      it.self->send(what::held, it.index);
    }
    return true;
  }

  struct keypad {
    bool waiting = false;  // for the code of `card`
    std::uint32_t card = 0;
    std::uint32_t until = 0;
    metl::fixed_vector<std::uint8_t, 4> digits;
    int wrong = 0;
    std::uint32_t rests_until = 0;
  };

  metl::coro::scheduler<kDoors> tasks_;
  keypad keypad_;
  std::array<door, kDoors> doors_{};
  std::array<bool, kDoors> was_open_{};
  bool was_fire_ = false;
  timers timers_;
  std::array<std::uint32_t, kDoors> buzzes_{};
  events::listener_id siren_id_;
  events::listener_id guard_id_;
  std::array<use, 20> uses_;
  metl::intrusive_list<use> recent_;
};

// ---- The model: the building, its people and the office
// ----------------------------------------------------------------

class building {
 public:
  counters expected{};
  std::uint32_t refused = 0;
  std::uint32_t fires_in_change = 0;
  std::uint32_t most_cards = 0;
  std::uint32_t late_codes = 0;
  std::uint32_t followers = 0;
  std::uint32_t alarms_while_typing = 0;
  std::uint32_t changed_while_typing = 0;
  std::uint32_t keypad_rests = 0;

  building() {
    std::uint32_t number = 0;
    for (person& p : people_) {
      p.card = (g_dice.next() & 0xFFFF00u) | ++number;  // no two alike
    }
  }

  void step() {
    office();
    people();
    fire();
    board::raise(kTick);
    send_bits();
    const std::uint32_t t = g_ms;
    expect(t);
    c_.run();
    compare(t);
  }

  void finish() {
    CHECK(c_.logged == expected);
    CHECK(g_shown == expected);
    CHECK_EQ(c_.seen_by_guard, for_guard_);
    CHECK(c_.visits_ended_by_fire > 0u);
  }

 private:
  static constexpr std::size_t kPeople = 90;
  static constexpr std::uint32_t kNever = 0;

  struct person {
    std::uint32_t card = 0;
    bool listed = false;
    bool blocked = false;
    rights r{};
    std::uint32_t used_at = 0;
    std::size_t used_door = kDoors;
  };
  struct reader {
    int sent = -1;  // bits of the running frame; -1 for none
    int unplugged_at = kFrameBits;
    std::size_t who = 0;
    std::uint32_t bits = 0;
    bool damaged = false;
    std::uint32_t next = 500;
    bool complete = false;
    int length = kFrameBits;
  };
  // Who stands at the keypad, what they will type, and what the controller must have understood.
  struct typing {
    std::array<std::uint8_t, 8> keys{};
    std::size_t count = 0;
    std::size_t sent = 0;
    bool hesitates = false;  // before the last key, for too long
    bool alarm_comes = false;
    std::uint32_t key = 0;          // the last one on the line ...
    std::uint32_t key_at = kNever;  // ... and when the controller takes it
    bool asked = false;
    std::size_t who = 0;
    std::uint32_t until = 0;
    std::uint32_t code = 0;
    int digits = 0;
    int wrong = 0;
    std::uint32_t rests_until = 0;
  };
  struct place {
    bool open = false;
    bool visit = false;
    bool passed = false;  // the visitor has opened the door
    bool reported = false;
    bool next = false;
    std::uint32_t since = 0;
    std::uint32_t free_until = kNever;
    std::uint32_t buzz_until = kNever;
    std::uint32_t change_at = 1000;
  };

  person& someone() { return people_[g_dice.below(kPeople)]; }

  void office() {
    if (!g_dice.percent(3)) {
      return;
    }
    if (g_dice.below(700) == 0 && !g_fire) {
      g_fire_in_compare = true;
    }
    const bool armed = g_fire_in_compare;
    person& p = keys_.asked && g_dice.percent(20) ? people_[keys_.who] : someone();
    switch (g_dice.below(12)) {
      case 0:
      case 1:
        CHECK_EQ(c_.cards.remove(p.card), p.listed);
        listed_ -= p.listed ? 1u : 0u;
        p.listed = false;
        break;
      case 2:
      case 3: {
        const bool room = p.blocked || blocked_ < 10;
        CHECK_EQ(c_.cards.block(p.card), room);
        blocked_ += room && !p.blocked ? 1u : 0u;
        refused += room ? 0u : 1u;
        p.blocked = room;
        break;
      }
      case 4:
      case 5:
        CHECK_EQ(c_.cards.unblock(p.card), p.blocked);
        blocked_ -= p.blocked ? 1u : 0u;
        p.blocked = false;
        break;
      case 6:
        if (g_dice.percent(10)) {
          remove_group(static_cast<std::uint8_t>(g_dice.below(6)));
        } else {
          compare_list();
        }
        break;
      default: {
        const rights r{static_cast<std::uint8_t>(g_dice.below(16) | g_dice.below(16)),
                       static_cast<std::uint8_t>(g_dice.below(6)),
                       static_cast<std::uint16_t>(g_dice.below(10000))};
        const bool room = p.listed || listed_ < 48;
        CHECK_EQ(c_.cards.add(p.card, r), room);
        refused += room ? 0u : 1u;
        if (room) {
          listed_ += p.listed ? 0u : 1u;
          p.listed = true;
          p.r = r;
        }
        break;
      }
    }
    CHECK_EQ(c_.cards.size(), listed_);
    most_cards = listed_ > most_cards ? listed_ : most_cards;
    fires_in_change += armed && g_fire ? 1u : 0u;
    g_fire_in_compare = false;
    if (g_dice.below(1200) == 0) {
      g_fire_when_locking = g_dice.percent(50) ? moment::before : moment::inside;
    }
  }

  void remove_group(std::uint8_t group) {
    std::size_t gone = 0;
    for (person& p : people_) {
      if (p.listed && p.r.group == group) {
        p.listed = false;
        ++gone;
      }
    }
    listed_ -= static_cast<std::uint32_t>(gone);
    const auto in_group = [group](std::uint32_t, rights r) { return r.group == group; };
    CHECK_EQ(c_.cards.remove_if(in_group), gone);
  }

  void compare_list() {
    std::uint32_t before = 0;
    std::uint32_t seen = 0;
    const auto check_one = [&](std::uint32_t card, rights r) {
      CHECK(card > before);
      before = card;
      ++seen;
      const person* const p = find(card);
      CHECK(p != nullptr);
      if (p != nullptr) {
        CHECK(p->listed);
        CHECK_EQ(p->r.doors, r.doors);
        CHECK_EQ(p->r.group, r.group);
        CHECK_EQ(p->r.code, r.code);
      }
    };
    c_.cards.visit(check_one);
    CHECK_EQ(seen, listed_);
  }

  const person* find(std::uint32_t card) const {
    for (const person& p : people_) {
      if (p.card == card) {
        return &p;
      }
    }
    return nullptr;
  }

  // Doors move when people push them. Now and then someone forces one.
  void people() {
    for (std::size_t d = 0; d < kDoors; ++d) {
      place& it = places_[d];
      if (g_ms < it.change_at) {
        continue;
      }
      if (it.open) {
        it.open = false;
        it.change_at = g_ms + 200 + g_dice.below(1500);
      } else if ((g_free >> d & 1u) != 0 || g_dice.below(4000) == 0) {
        it.open = true;
        it.change_at = g_ms + (g_dice.percent(50) ? 5000 + g_dice.below(3000) : 300 + g_dice.below(2000));
      }
      c_.sensor[d] = it.open;
    }
  }

  void fire() {
    if (g_fire) {
      if (fire_ends_ == kNever) {
        fire_ends_ = g_ms + 1000 + g_dice.below(4000);
      } else if (g_ms >= fire_ends_) {
        fire_ends_ = kNever;
        c_.end_fire();
      }
    } else if (g_dice.below(60000) == 0) {
      g_fire_line = true;
      board::raise(kFire);
      CHECK_EQ(g_free, kAllDoors);
    }
  }

  void send_bits() {
    for (std::size_t d = 0; d < kDoors; ++d) {
      reader& r = readers_[d];
      r.complete = false;
      if (r.sent < 0) {
        if (g_ms < r.next) {
          continue;
        }
        r.length = kFrameBits;
        if (d == kKeypadDoor && keys_.sent < keys_.count) {
          press(r);
          continue;
        }
        const bool again = g_dice.percent(20);
        r.who = again ? r.who : g_dice.below(kPeople);
        for (int i = 0;
             i < 4 && !again && !(d == kKeypadDoor ? may(people_[r.who], d) : people_[r.who].listed);
             ++i) {
          r.who = g_dice.below(kPeople);  // most visitors are known
        }
        r.bits = encode(people_[r.who].card);
        r.damaged = g_dice.percent(5);
        r.bits ^= r.damaged ? 1u << g_dice.below(kFrameBits) : 0u;
        r.unplugged_at = g_dice.percent(4) ? static_cast<int>(1 + g_dice.below(kFrameBits - 1)) : kFrameBits;
        r.sent = 0;
      }
      g_line_reader = d;
      g_line_bit = r.bits >> (r.length - 1 - r.sent) & 1u;
      board::raise(kBit);
      if (++r.sent == r.unplugged_at) {
        r.complete = r.sent == kFrameBits;
        const std::uint32_t bits = r.bits >> (r.length - r.sent);
        const std::uint32_t k = bits % 16;
        if (d == kKeypadDoor && r.sent == kKeyBits && bits == (15 - k) * 16 + k) {
          keys_.key = k;
          keys_.key_at = g_ms + kFrameEnds;
        }
        r.sent = -1;
        r.next = g_ms + 380 + g_dice.below(3000);
        if (d == kKeypadDoor && keys_.sent < keys_.count) {
          r.next = g_ms + 100 + g_dice.below(700);
          if (keys_.hesitates && keys_.sent + 1 == keys_.count) {
            r.next += kCodeWithin;
          }
        }
      }
    }
  }

  // The next key goes out from the next millisecond on.
  void press(reader& r) {
    if (keys_.alarm_comes && keys_.sent == 2 && !g_fire) {
      // A short false alarm between two keys. The visitor stays and types on, for nothing.
      keys_.alarm_comes = false;
      ++alarms_while_typing;
      g_fire_line = true;
      board::raise(kFire);
      fire_ends_ = g_ms + 300;
      r.next = g_ms + 500;
      return;
    }
    const std::uint32_t k = keys_.keys[keys_.sent++];
    r.bits = (k ^ 0xFu) << 4 | k;
    r.length = r.unplugged_at = kKeyBits;
    if (g_dice.percent(4)) {  // then nobody knows which key it was
      r.bits ^= 1u << g_dice.below(kKeyBits);
    }
    r.damaged = false;
    r.sent = 0;
  }

  // The card was good, so its owner types: the code, now and then with a mistake.
  void start_typing(std::size_t who, std::uint32_t t) {
    keys_.asked = true;
    keys_.who = who;
    keys_.until = t + kCodeWithin;
    keys_.digits = 0;
    keys_.code = 0;
    keys_.count = keys_.sent = 0;
    const auto add = [this](std::uint32_t k) { keys_.keys[keys_.count++] = static_cast<std::uint8_t>(k); };
    std::uint32_t code = people_[who].r.code;
    // In turn, so that each of them happens in every run.
    const std::uint32_t turn = typed_++ % 9;
    if (turn == 1) {  // begins wrong, and notices
      add(g_dice.below(10));
      add(g_dice.below(10));
      add(kClearKey);
    } else if (turn >= 3 && turn <= 5) {
      code = (code + 1 + g_dice.below(9998)) % 10000;
    }
    const std::uint32_t digits = turn == 6 ? 3 : 4;  // or walks away
    keys_.hesitates = turn == 2 || turn == 7;
    keys_.alarm_comes = turn == 8;
    for (std::uint32_t i = 0, unit = 1000; i < digits; ++i, unit /= 10) {
      add(code / unit % 10);
    }
    readers_[kKeypadDoor].next = t + 200 + g_dice.below(500);
  }

  void take_key(std::uint32_t t) {
    if (keys_.asked && t >= keys_.until) {
      keys_.asked = false;
      ++late_codes;
    }
    if (keys_.key_at == kNever || t < keys_.key_at) {
      return;
    }
    keys_.key_at = kNever;
    if (g_fire || !keys_.asked) {
      return;
    }
    if (keys_.key == kClearKey) {
      keys_.digits = 0;
      keys_.code = 0;
      return;
    }
    if (keys_.key > 9) {
      return;
    }
    keys_.code = keys_.code * 10 + keys_.key;
    if (++keys_.digits < 4) {
      return;
    }
    keys_.asked = false;
    const person& p = people_[keys_.who];
    if (!may(p, kKeypadDoor)) {
      ++changed_while_typing;
      refuse(kKeypadDoor, t, p.blocked ? what::blocked : what::denied);
    } else if (keys_.code == p.r.code) {
      keys_.wrong = 0;
      welcome(kKeypadDoor, t);
    } else {
      refuse(kKeypadDoor, t, what::wrong_code);
      if (++keys_.wrong == kWrongCodes) {
        keys_.wrong = 0;
        keys_.rests_until = t + kKeypadRests;
        ++keypad_rests;
      }
    }
  }

  static bool may(const person& p, std::size_t d) {
    return p.listed && !p.blocked && (p.r.doors >> d & 1u) != 0;
  }

  void count(what kind) {
    ++expected[static_cast<std::size_t>(kind)];
    for_guard_ += guard_awake_ ? 1u : 0u;
    guard_awake_ = guard_awake_ || kind == what::forced || kind == what::fire;
  }

  void alarm(std::uint32_t t) { siren_until_ = t < siren_until_ ? siren_until_ : t + kSirenFor; }

  // What the controller must do in this millisecond.
  void expect(std::uint32_t t) {
    if (g_fire && !was_fire_) {
      count(what::fire);
      alarm(t);
      for (place& it : places_) {
        it.visit = false;
        it.next = false;
        it.free_until = kNever;
      }
      keys_.asked = false;
    }
    was_fire_ = g_fire;
    for (std::size_t d = 0; d < kDoors; ++d) {
      place& it = places_[d];
      if (it.open && !was_open_[d] && !g_fire && !it.visit) {
        count(what::forced);
        alarm(t);
      }
      was_open_[d] = it.open;
      if (d == kKeypadDoor) {
        take_key(t);
      }
      if (readers_[d].complete && !g_fire) {
        card(d, t);
      }
    }
    for (place& it : places_) {
      if (!it.visit) {
        continue;
      }
      if (!it.passed) {
        if (it.open) {
          it.passed = true;
          it.since = t;
          it.free_until = kNever;
        } else if (t >= it.free_until) {
          it.visit = false;
          it.free_until = kNever;
        }
      } else if (!it.open) {
        it.visit = it.next;
        it.passed = it.reported = false;
        it.since = t;
        it.free_until = it.next ? t + kFreeFor : kNever;
        followers += it.next ? 1u : 0u;
        it.next = false;
      } else if (!it.reported && t - it.since >= kHeldAfter) {
        it.reported = true;
        count(what::held);
      }
    }
  }

  void card(std::size_t d, std::uint32_t t) {
    if (readers_[d].damaged) {
      count(what::damaged);
      return;
    }
    person& p = people_[readers_[d].who];
    if (p.used_door == d && t - p.used_at < kSameCard) {
      count(what::repeated);
      return;
    }
    p.used_door = d;
    p.used_at = t;
    if (d == kKeypadDoor) {
      keys_.asked = false;
    }
    if (!may(p, d)) {
      refuse(d, t, p.blocked ? what::blocked : what::denied);
    } else if (d != kKeypadDoor) {
      welcome(d, t);
    } else if (t < keys_.rests_until) {
      refuse(d, t, what::denied);
    } else {
      count(what::asked);
      places_[d].buzz_until = t + kShortBuzz;
      start_typing(readers_[d].who, t);
    }
  }

  void refuse(std::size_t d, std::uint32_t t, what why) {
    count(why);
    places_[d].buzz_until = t + kLongBuzz;
  }

  void welcome(std::size_t d, std::uint32_t t) {
    place& it = places_[d];
    count(what::granted);
    it.buzz_until = t + kShortBuzz;
    it.since = t;
    if (!it.visit) {
      it.visit = true;
      it.passed = false;
      it.reported = false;
    }
    if (!it.passed) {
      it.free_until = t + kFreeFor;
    }
    it.next = it.passed;
  }

  void compare(std::uint32_t t) {
    std::size_t visits = 0;
    for (std::size_t d = 0; d < kDoors; ++d) {
      const place& it = places_[d];
      CHECK_EQ((g_free >> d & 1u) != 0, g_fire || it.free_until != kNever);
      CHECK_EQ(c_.buzzer[d], t < it.buzz_until);
      visits += it.visit ? 1u : 0u;
    }
    CHECK_EQ(c_.siren, t < siren_until_);
    CHECK_EQ(c_.busy_doors(), visits);
  }

  controller c_;
  std::array<person, kPeople> people_{};
  std::array<reader, kDoors> readers_{};
  std::array<place, kDoors> places_{};
  typing keys_;
  bool guard_awake_ = false;
  std::uint32_t for_guard_ = 0;
  std::uint32_t typed_ = 0;
  std::array<bool, kDoors> was_open_{};
  bool was_fire_ = false;
  std::uint32_t fire_ends_ = kNever;
  std::uint32_t siren_until_ = 0;
  std::uint32_t listed_ = 0;
  std::uint32_t blocked_ = 0;
};

}  // namespace

int main() {
  std::printf("door_controller_test: seed %lu\n", static_cast<unsigned long>(METL_SCENARIO_SEED));
  static building b;
  // The fire interrupt looks at its line, so a timer may raise it as well.
  board::start({&on_fire, &on_bit, &on_tick}, 1u << kFire);
  for (std::uint32_t i = 0; i < 300000; ++i) {
    b.step();
  }
  board::stop();
  b.finish();

  const auto number = [](what kind) {
    return static_cast<unsigned long>(b.expected[static_cast<std::size_t>(kind)]);
  };
  CHECK(b.refused > 0u);
  CHECK(b.fires_in_change > 0u);
  CHECK_EQ(b.most_cards, 48u);
  CHECK(b.late_codes > 0u);
  CHECK(b.followers > 0u);
  CHECK(b.alarms_while_typing > 0u);
  CHECK(b.changed_while_typing > 0u);
  for (const std::uint32_t n : b.expected) {
    CHECK(n > 0u);
  }
  std::printf(
      "  300 s; granted %lu, denied %lu, blocked %lu, repeated %lu, damaged %lu, held %lu, forced %lu, "
      "fires %lu, in a change %lu, refused %lu\n"
      "  codes asked %lu, wrong %lu, late %lu, list changed %lu, keypad rests %lu, followers %lu\n",
      number(what::granted),
      number(what::denied),
      number(what::blocked),
      number(what::repeated),
      number(what::damaged),
      number(what::held),
      number(what::forced),
      number(what::fire),
      static_cast<unsigned long>(b.fires_in_change),
      static_cast<unsigned long>(b.refused),
      number(what::asked),
      number(what::wrong_code),
      static_cast<unsigned long>(b.late_codes),
      static_cast<unsigned long>(b.changed_while_typing),
      static_cast<unsigned long>(b.keypad_rests),
      static_cast<unsigned long>(b.followers));
  return metl_test::exit_code();
}
