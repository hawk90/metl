// A radio gateway for 100 sensors.
//
// The sensors send readings, and now and then an alarm, over three radios. The gateway
// passes each message on to an uplink and to a log, exactly once, and answers the
// sensor. A sensor sends a message again until it hears the answer.
//
//   radios (3 interrupts) -> a queue each -> main loop -> packet pool -> uplink
//                                              |                      -> log
//                                              |                      -> alarm display
//                                              +-> answers, alarms first
//
// The trouble, all of it at the same time:
//
//   - the air loses, doubles, damages and delays packets, and so changes their order;
//   - there is room for 64 sensors, so quiet ones are forgotten and come back;
//   - the uplink stops for a while, and the packet pool runs dry;
//   - the sender must be silent for a while, as the rules for radio bands demand, and
//     someone removes a sensor while its answer waits. Its place may belong to another
//     one by then: the answer must not reach that one.
//
// The rule that makes this work: a message the gateway cannot keep is not answered, so
// the sensor sends it again. Nothing is lost by running out of room.
//
// To know a repeated message, the gateway remembers the last ones, and for how long is no
// matter of taste: a sensor may repeat a message until it gives up. So it forgets by age
// and never by count. If its memory is full of messages that can still come again, it
// takes no new ones.
//
// The sensors and the air are the model. They know what was sent, and compare.

#include "board.hpp"
#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <metl/crc16.hpp>
#include <metl/fixed_priority_queue.hpp>
#include <metl/fixed_queue.hpp>
#include <metl/fixed_vector.hpp>
#include <metl/handle_pool.hpp>
#include <metl/hash.hpp>
#include <metl/intrusive_ptr.hpp>
#include <metl/object_pool.hpp>
#include <metl/span.hpp>
#include <metl/spsc_queue.hpp>
#include <metl/static_unordered_map.hpp>
#include <metl/static_unordered_set.hpp>
#include <metl/versioned_handle.hpp>

namespace {

// A sensor repeats a message for this many steps, and no packet is on its way for longer.
constexpr std::uint32_t kGivesUpAfter = 3000;
constexpr std::uint32_t kLongestDelay = 150;

// ---- What is in the air -----------------------------------------------------------------

constexpr std::size_t kFrameSize = 10;
using frame = std::array<std::uint8_t, kFrameSize>;  // sensor 4, number 2, kind 1, value 1, CRC 2

struct message {
  std::uint32_t sensor = 0;
  std::uint16_t number = 0;
  bool alarm = false;
  std::uint8_t value = 0;
};

frame encode(const message& m) {
  frame f{static_cast<std::uint8_t>(m.sensor >> 24),
          static_cast<std::uint8_t>(m.sensor >> 16),
          static_cast<std::uint8_t>(m.sensor >> 8),
          static_cast<std::uint8_t>(m.sensor),
          static_cast<std::uint8_t>(m.number >> 8),
          static_cast<std::uint8_t>(m.number),
          static_cast<std::uint8_t>(m.alarm ? 1 : 0),
          m.value,
          0,
          0};
  const std::uint16_t crc = metl::crc16(metl::span<const std::uint8_t>(f.data(), kFrameSize - 2));
  f[8] = static_cast<std::uint8_t>(crc >> 8);
  f[9] = static_cast<std::uint8_t>(crc);
  return f;
}

bool decode(const frame& f, message& m) {
  const std::uint16_t crc = metl::crc16(metl::span<const std::uint8_t>(f.data(), kFrameSize - 2));
  if (f[8] != static_cast<std::uint8_t>(crc >> 8) || f[9] != static_cast<std::uint8_t>(crc)) {
    return false;
  }
  m.sensor = (std::uint32_t{f[0]} << 24) | (std::uint32_t{f[1]} << 16) | (std::uint32_t{f[2]} << 8) | f[3];
  m.number = static_cast<std::uint16_t>((f[4] << 8) | f[5]);
  m.alarm = f[6] != 0;
  m.value = f[7];
  return true;
}

// ---- The radios: their hardware buffers, and one interrupt each ----------------------------

struct radio {
  metl::spsc_queue<frame, 8> air;       // what the hardware holds
  metl::spsc_queue<frame, 4> received;  // interrupt -> main loop
  volatile std::uint32_t overruns = 0;  // written by the interrupt only
};
std::array<radio, board::interrupt_count> g_radios;

template <unsigned N>
void on_radio() {
  frame f{};
  while (g_radios[N].air.try_pop(f)) {
    if (N > 0 && f[5] % 4 == 0) {
      board::raise(N - 1);  // a more urgent radio, in the middle of this one's work
    }
    if (!g_radios[N].received.try_push(f)) {
      g_radios[N].overruns = g_radios[N].overruns + 1;
    }
  }
}

// ---- The gateway ------------------------------------------------------------------------------

struct packet {
  explicit packet(const message& from) noexcept : content(from) {}
  message content;

 private:
  mutable std::uint32_t users_ = 0;
  friend void intrusive_ptr_add_ref(const packet* p) noexcept { ++p->users_; }
  friend void intrusive_ptr_release(const packet* p) noexcept;
};

metl::object_pool<packet, 10> g_packets;

void intrusive_ptr_release(const packet* p) noexcept {
  if (--p->users_ == 0) {
    g_packets.destroy(const_cast<packet*>(p));
  }
}

using packet_ptr = metl::intrusive_ptr<packet>;

struct message_id {
  std::uint32_t sensor;
  std::uint32_t number;
  friend bool operator==(const message_id& a, const message_id& b) noexcept {
    return a.sensor == b.sensor && a.number == b.number;
  }
};

struct remembered {
  message_id id;
  std::uint32_t since;
};

struct message_id_hash {
  std::size_t operator()(const message_id& id) const noexcept {
    return metl::hash_combine_all(id.sensor, id.number);
  }
};

class gateway {
 public:
  struct known_sensor {
    std::uint32_t id;
    std::uint32_t last_heard;
  };
  using sensor_pool = metl::handle_pool<known_sensor, 64>;
  using sensor_handle = sensor_pool::handle_type;

  struct answer {
    bool alarm;
    std::uint32_t order;
    sensor_handle to;
    std::uint32_t meant_for;  // for the checks: the handle alone must be enough
    std::uint16_t number;
  };
  struct less_urgent {
    bool operator()(const answer& a, const answer& b) const noexcept {
      return a.alarm != b.alarm ? b.alarm : a.order > b.order;
    }
  };

  // Counted, so that the end can show that each kind of trouble happened.
  std::uint32_t damaged = 0;
  std::uint32_t repeated = 0;
  std::uint32_t no_room = 0;
  std::uint32_t memory_full = 0;
  std::uint32_t pool_dry = 0;
  std::uint32_t forgotten = 0;
  std::uint32_t stale_answers = 0;

  void receive(std::uint32_t now) {
    for (radio& r : g_radios) {
      frame f{};
      while (r.received.try_pop(f)) {
        message m;
        if (decode(f, m)) {
          handle(m, now);
        } else {
          ++damaged;
        }
      }
    }
  }

  // One answer, the most urgent. False if there is none.
  bool next_answer(std::uint32_t& sensor, std::uint16_t& number) {
    while (!answers_.empty()) {
      const answer a = answers_.top();
      answers_.pop();
      for (const answer& waiting : answers_.as_span()) {
        CHECK(a.alarm || !waiting.alarm);
        CHECK(a.alarm != waiting.alarm || a.order < waiting.order);
      }
      const known_sensor* to = sensors_.get(a.to);
      if (to == nullptr) {
        ++stale_answers;  // forgotten meanwhile; it will ask again
        continue;
      }
      CHECK_EQ(to->id, a.meant_for);
      sensor = to->id;
      number = a.number;
      return true;
    }
    return false;
  }

  metl::fixed_queue<packet_ptr, 8> uplink;
  metl::fixed_queue<packet_ptr, 8> log;
  metl::fixed_queue<packet_ptr, 4> display;  // alarms, until someone has read them

  // Someone takes the sensor out of the list. It may well be in the next one.
  void remove(std::uint32_t id) {
    if (const sensor_handle* known = by_id_.find_value(id)) {
      CHECK(sensors_.destroy(*known));
      CHECK(by_id_.erase(id));
    }
  }

  void check_consistent() const {
    CHECK_EQ(sensors_.size(), by_id_.size());
    for (const auto& entry : by_id_) {
      const known_sensor* s = sensors_.get(entry.value);
      CHECK(s != nullptr);
      CHECK(s != nullptr && s->id == entry.key);
    }
    CHECK_EQ(seen_.size(), seen_order_.size());
  }

 private:
  sensor_handle find_or_add(std::uint32_t id, std::uint32_t now) {
    if (const sensor_handle* known = by_id_.find_value(id)) {
      known_sensor* const sensor = sensors_.get(*known);
      CHECK(sensor != nullptr);
      if (sensor != nullptr) {
        sensor->last_heard = now;
      }
      return *known;
    }
    if (sensors_.full()) {
      forget_quietest();
    }
    const sensor_handle added = sensors_.try_emplace(known_sensor{id, now});
    CHECK(added.valid());
    CHECK(by_id_.try_emplace(id, added).second);
    return added;
  }

  void forget_quietest() {
    sensor_handle quietest;
    std::uint32_t id = 0;
    std::uint32_t since = ~std::uint32_t{0};
    for (const auto& entry : by_id_) {
      const known_sensor* const sensor = sensors_.get(entry.value);
      CHECK(sensor != nullptr);
      if (sensor != nullptr && sensor->last_heard < since) {
        since = sensor->last_heard;
        quietest = entry.value;
        id = entry.key;
      }
    }
    CHECK(by_id_.erase(id));
    CHECK(sensors_.destroy(quietest));
    ++forgotten;
  }

  void handle(const message& m, std::uint32_t now) {
    const sensor_handle from = find_or_add(m.sensor, now);
    const message_id id{m.sensor, m.number};
    if (seen_.contains(id)) {
      ++repeated;  // the answer was lost; answer again, deliver nothing
    } else if (!keep(m, id, now)) {
      return;  // no answer: the sensor sends it again
    }
    // No room for the answer is no harm either.
    static_cast<void>(answers_.try_push(answer{m.alarm, order_++, from, m.sensor, m.number}));
  }

  bool keep(const message& m, const message_id& id, std::uint32_t now) {
    while (!seen_order_.empty() && now - seen_order_.front().since > kGivesUpAfter + kLongestDelay) {
      CHECK(seen_.erase(seen_order_.front().id));
      seen_order_.pop();
    }
    if (seen_order_.full()) {
      ++memory_full;
      return false;
    }
    if (uplink.full() || log.full() || (m.alarm && display.full())) {
      ++no_room;
      return false;
    }
    packet* raw = g_packets.try_emplace(m);
    if (raw == nullptr) {
      ++pool_dry;
      return false;
    }
    packet_ptr p(raw, metl::retain_ref);
    CHECK(uplink.try_push(p));
    if (m.alarm) {
      CHECK(display.try_push(p));
    }
    CHECK(log.try_push(std::move(p)));
    CHECK(seen_.try_emplace(id).second);
    CHECK(seen_order_.try_push(remembered{id, now}));
    return true;
  }

  static constexpr std::size_t kMemory = 320;

  sensor_pool sensors_;
  metl::static_unordered_map<std::uint32_t, sensor_handle, 64> by_id_;
  metl::static_unordered_set<message_id, kMemory, message_id_hash> seen_;
  metl::fixed_queue<remembered, kMemory> seen_order_;
  metl::fixed_priority_queue<answer, 16, less_urgent> answers_;
  std::uint32_t order_ = 0;
};

// ---- The model: the sensors and the air ----------------------------------------------------------

constexpr std::size_t kSensors = 100;
constexpr std::uint16_t kMessages = 40;  // from each sensor; a bit each in std::uint64_t

// What one reader got from one sensor.
struct deliveries {
  std::uint64_t got = 0;   // a bit for each message
  std::uint16_t next = 0;  // no message before this one may come any more
};

struct sensor {
  std::uint32_t id = 0;
  std::uint16_t number = 0;    // the message it is sending
  std::uint32_t started = 0;   // when it first sent that one
  std::uint32_t next_try = 0;  // when to send, or to send again
  std::uint32_t patience = 0;  // grows with every try; 0 before the first
  std::uint64_t answered = 0;  // a bit for each message
  deliveries uplink;
  deliveries log;
  bool finished() const { return number == kMessages; }
};

std::uint32_t id_of(std::size_t index) {
  return 0xC0DE0000u + static_cast<std::uint32_t>(index) * 64u;  // the low bits say nothing
}

message message_of(const sensor& s) {
  const auto mixed = static_cast<std::uint8_t>(metl::hash_combine_all(s.id, s.number));
  return message{s.id, s.number, mixed % 8 == 0, mixed};
}

struct delayed_frame {
  std::uint32_t arrives;
  unsigned channel;
  frame content;
};

class world {
 public:
  explicit world(std::uint32_t seed) : dice_(seed) {
    for (std::size_t i = 0; i < kSensors; ++i) {
      sensors_[i].id = id_of(i);
      sensors_[i].next_try = dice_.below(2000);
    }
  }

  std::uint32_t lost = 0;
  std::uint32_t uplink_pauses = 0;
  std::uint32_t given_up = 0;

  // Returns whether every sensor got through its messages.
  bool run_until_done(gateway& g, std::uint32_t limit) {
    for (now_ = 0; now_ < limit; ++now_) {
      send_messages();
      deliver_frames();
      g.receive(now_);
      if (dice_.below(100) == 0) {
        g.remove(dice_.percent(50) ? last_sender_ : id_of(dice_.below(kSensors)));
      }
      std::uint32_t to = 0;
      std::uint16_t number = 0;
      const bool may_send = now_ % 256 < 192;
      if (may_send && g.next_answer(to, number) && !dice_.percent(20)) {
        hear_answer(to, number);
      }
      drain(g);
      if (now_ % 512 == 0) {
        g.check_consistent();
      }
      if (finished_ == kSensors) {
        return true;
      }
    }
    return false;
  }

  // After the last answer: late copies still arrive, and both queues run empty.
  void settle(gateway& g) {
    for (int i = 0; i < 200; ++i) {
      ++now_;
      deliver_frames();
      g.receive(now_);
      std::uint32_t to = 0;
      std::uint16_t number = 0;
      static_cast<void>(g.next_answer(to, number));
      take(g.uplink, &sensor::uplink);
      take(g.log, &sensor::log);
      g.display.clear();
    }
  }

  void check_all_delivered() const {
    for (const sensor& s : sensors_) {
      CHECK_EQ(s.uplink.got & s.answered, s.answered);  // answered means kept
      CHECK_EQ(s.log.got, s.uplink.got);
    }
    CHECK(in_the_air_.empty());
  }

  std::uint32_t now() const { return now_; }

 private:
  void send_messages() {
    // A few sensors look at the clock in each step.
    for (std::size_t k = 0; k < 10; ++k) {
      sensor& s = sensors_[(now_ * 10 + k) % kSensors];
      if (s.finished() || now_ < s.next_try) {
        continue;
      }
      if (s.patience == 0) {
        s.started = now_;
      } else if (now_ - s.started > kGivesUpAfter) {
        ++given_up;
        next_message(s);
        continue;
      }
      transmit(encode(message_of(s)));
      last_sender_ = s.id;
      s.patience = s.patience < 640 ? s.patience * 2 + 40 : s.patience;
      s.next_try = now_ + s.patience + dice_.below(40);
    }
  }

  void transmit(const frame& f) {
    if (dice_.percent(15)) {
      ++lost;
      return;
    }
    const int copies = dice_.percent(15) ? 2 : 1;
    for (int i = 0; i < copies; ++i) {
      delayed_frame d{now_ + (dice_.percent(20) ? dice_.below(kLongestDelay) : 0),
                      dice_.below(board::interrupt_count),
                      f};
      if (dice_.percent(5)) {
        d.content[dice_.below(kFrameSize)] ^= static_cast<std::uint8_t>(1u << dice_.below(8));
      }
      if (!in_the_air_.try_push_back(d)) {
        ++lost;
      }
    }
  }

  void deliver_frames() {
    for (std::size_t i = 0; i < in_the_air_.size();) {
      delayed_frame& d = in_the_air_[i];
      if (d.arrives > now_) {
        ++i;
        continue;
      }
      if (!g_radios[d.channel].air.try_push(d.content)) {
        ++lost;
      }
      const unsigned channel = d.channel;
      d = in_the_air_.back();
      in_the_air_.pop_back();
      if (dice_.percent(70)) {
        board::raise(channel);  // or the frame waits for the next one, or for a timer
      }
    }
    if (now_ % 8 == 0) {
      for (unsigned i = 0; i < board::interrupt_count; ++i) {
        board::raise(i);
      }
    }
  }

  void hear_answer(std::uint32_t id, std::uint16_t number) {
    sensor& s = sensors_[(id - id_of(0)) / 64u];
    CHECK_EQ(s.id, id);
    if (s.finished() || number != s.number) {
      CHECK(number < s.number);  // an answer to an older message, never to a newer one
      return;
    }
    s.answered |= std::uint64_t{1} << number;
    next_message(s);
  }

  void next_message(sensor& s) {
    ++s.number;
    s.patience = 0;
    // Some sensors are quiet for long, and the gateway forgets them.
    s.next_try = now_ + dice_.below(dice_.percent(10) ? 4000 : 200);
    finished_ += s.finished() ? 1u : 0u;
  }

  void drain(gateway& g) {
    if (uplink_back_ <= now_ && dice_.below(1000) == 0) {
      uplink_back_ = now_ + 300;
      ++uplink_pauses;
    }
    if (uplink_back_ <= now_ && !g.uplink.empty()) {
      receive_one(g.uplink, &sensor::uplink);
    }
    // The log writes in blocks, so it holds on to packets that the uplink is done with.
    if (now_ % 16 == 0) {
      take(g.log, &sensor::log);
    }
    if (!g.display.empty() && dice_.below(60) == 0) {
      g.display.pop();
    }
  }

  void take(metl::fixed_queue<packet_ptr, 8>& from, deliveries sensor::* reader) {
    while (!from.empty()) {
      receive_one(from, reader);
    }
  }

  // Never twice, and in the order in which the sensor sent them.
  void receive_one(metl::fixed_queue<packet_ptr, 8>& from, deliveries sensor::* reader) {
    const message m = from.front()->content;
    from.pop();
    sensor& s = sensors_[(m.sensor - id_of(0)) / 64u];
    CHECK_EQ(m.sensor, s.id);
    deliveries& d = s.*reader;
    CHECK(m.number >= d.next);
    CHECK_EQ((d.got >> m.number) & 1u, 0u);
    sensor as_sent = s;
    as_sent.number = m.number;
    const message want = message_of(as_sent);
    CHECK_EQ(m.value, want.value);
    CHECK_EQ(m.alarm, want.alarm);
    d.got |= std::uint64_t{1} << m.number;
    d.next = static_cast<std::uint16_t>(m.number + 1);
  }

  dice dice_;
  std::array<sensor, kSensors> sensors_;
  metl::fixed_vector<delayed_frame, 64> in_the_air_;
  std::uint32_t now_ = 0;
  std::uint32_t uplink_back_ = 0;
  std::uint32_t last_sender_ = 0;
  std::size_t finished_ = 0;
};

gateway g_gateway;

}  // namespace

int main() {
  std::printf("radio_gateway_test: seed %lu\n", static_cast<unsigned long>(METL_SCENARIO_SEED));
  static world w(METL_SCENARIO_SEED);
  board::start({&on_radio<0>, &on_radio<1>, &on_radio<2>}, 7);

  gateway& g = g_gateway;
  CHECK(w.run_until_done(g, 400000));
  w.settle(g);
  board::stop();

  w.check_all_delivered();
  g.check_consistent();
  CHECK(g_packets.empty());  // every packet came back

  // Each kind of trouble happened, or the checks above mean little.
  CHECK(w.lost > 100u);
  CHECK(w.uplink_pauses > 2u);
  CHECK(g.damaged > 20u);
  CHECK(g.repeated > 100u);
  CHECK(g.no_room > 20u);
  CHECK(g.pool_dry > 0u);
  CHECK(g.stale_answers > 0u);
  CHECK(g.forgotten > 20u);

  std::uint32_t overruns = 0;
  for (const radio& r : g_radios) {
    overruns += r.overruns;
  }
  std::printf(
      "  %lu steps; lost %lu, damaged %lu, repeated %lu, overruns %lu, no room %lu, pool dry %lu, "
      ""
      "forgotten %lu, stale answers %lu, memory full %lu, given up %lu\n",
      static_cast<unsigned long>(w.now()),
      static_cast<unsigned long>(w.lost),
      static_cast<unsigned long>(g.damaged),
      static_cast<unsigned long>(g.repeated),
      static_cast<unsigned long>(overruns),
      static_cast<unsigned long>(g.no_room),
      static_cast<unsigned long>(g.pool_dry),
      static_cast<unsigned long>(g.forgotten),
      static_cast<unsigned long>(g.stale_answers),
      static_cast<unsigned long>(g.memory_full),
      static_cast<unsigned long>(w.given_up));
  return metl_test::exit_code();
}
