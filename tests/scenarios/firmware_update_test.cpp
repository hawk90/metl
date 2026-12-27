// A device that gets new firmware over a bad line, and must never be left without any.
//
//   line -> interrupt per byte -> packets -> unpacked as they come -> the slot not in use
//   boot loader: which slot, is it whole, how often has it been tried?
//   watchdog -> interrupt -> restart
//
// The flash has two slots for programs and two sectors for the record that says which one
// runs. A new program is on trial: only when it says that it works does it replace the
// old one, and after three starts without that the old one comes back.
//
// What goes wrong: packets are lost, damaged, sent twice or in the wrong order; the image
// is damaged before it is sent, made for another product, older, or too large; the new
// program hangs; a write to flash does not take; and the power fails, first at every
// single step of an update, then at random.
//
// The model makes the images and compares every byte of what the boot loader starts.

#include "board.hpp"
#include "flash.hpp"
#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <metl/arena_allocator.hpp>
#include <metl/coro/protothread.hpp>
#include <metl/crc16.hpp>
#include <metl/endian.hpp>
#include <metl/optional.hpp>
#include <metl/span.hpp>

namespace {

constexpr unsigned kWatchdog = 0;
constexpr unsigned kReceive = 1;
constexpr unsigned kTick = 2;

dice g_dice(static_cast<std::uint32_t>(METL_SCENARIO_SEED));  // main loop only

// ---- Interrupts -----------------------------------------------------------------------------------

constexpr std::size_t kData = 64;
constexpr std::size_t kPacket = 4 + kData + 2;
constexpr std::uint32_t kGap = 5;         // a longer pause ends a packet
constexpr std::uint32_t kPatience = 100;  // of the watchdog

volatile std::uint32_t g_ms = 0;
volatile std::uint32_t g_hungry = 0;
volatile bool g_restart = false;

struct receiver {
  volatile std::uint8_t bytes[kPacket] = {};
  volatile std::size_t count = 0;
  volatile std::uint32_t last = 0;
};
receiver g_receiver;
volatile std::uint8_t g_line = 0;

void on_watchdog() {
  if (g_hungry > kPatience) {
    g_restart = true;
  }
}

void on_receive() {
  if (g_receiver.count < kPacket) {
    g_receiver.bytes[g_receiver.count] = g_line;
    g_receiver.count = g_receiver.count + 1;
    g_receiver.last = g_ms;
  }
}

void on_tick() {
  g_ms = g_ms + 1;
  g_hungry = g_hungry + 1;
  if (g_hungry > kPatience) {
    board::raise(kWatchdog);
  }
}

void pass_time(std::uint32_t ms) {
  for (; ms > 0; --ms) {
    board::raise(kTick);
  }
}

// ---- Flash and images --------------------------------------------------------------------------------

constexpr std::size_t kSectorSize = 512;
constexpr std::size_t kSlotSectors = 4;
constexpr std::size_t kSlotSize = kSlotSectors * kSectorSize;
constexpr std::size_t kRecords = 2 * kSlotSectors;  // the first of two sectors

using flash = flash_model<kRecords + 2, kSectorSize>;
using unit = flash::unit;
constexpr std::size_t kUnit = flash::unit_size;
flash g_flash(g_dice, &pass_time);

template <typename T>
void put(std::uint8_t* to, T value) {
  const T big = metl::to_big_endian(value);
  std::memcpy(to, &big, sizeof(big));
}

template <typename T>
T get(const std::uint8_t* from) {
  T big;
  std::memcpy(&big, from, sizeof(big));
  return metl::from_big_endian(big);
}

// An image: product, version, size and CRC-16 of the program, and the program.
constexpr std::size_t kHeader = 16;
constexpr std::uint32_t kProduct = 0x5C007E12u;

struct header {
  std::uint32_t product;
  std::uint32_t version;
  std::uint16_t size;
  std::uint16_t crc;
};

header read_header(const std::uint8_t* at) {
  return {get<std::uint32_t>(at),
          get<std::uint32_t>(at + 4),
          get<std::uint16_t>(at + 8),
          get<std::uint16_t>(at + 10)};
}

const std::uint8_t* slot_at(std::size_t slot) {
  return &g_flash.bytes[slot * kSlotSize];
}

bool whole(std::size_t slot) {
  const header h = read_header(slot_at(slot));
  return h.product == kProduct && h.size <= kSlotSize - kHeader &&
         metl::crc16(slot_at(slot) + kHeader, h.size) == h.crc;
}

// ---- Which slot runs
// ---------------------------------------------------------------------------------------

struct choice {
  std::uint8_t run = 0;    // this slot is started
  std::uint8_t good = 0;   // this one is known to work
  std::uint8_t tries = 0;  // starts of a program on trial
  std::uint32_t number = 0;

  bool on_trial() const { return run != good; }
};

metl::optional<choice> read_choice(std::size_t sector) {
  const std::uint8_t* const at = &g_flash.bytes[(kRecords + sector) * kSectorSize];
  if (at[0] != 0xC7 || metl::crc16(at, kUnit) != get<std::uint16_t>(at + kUnit)) {
    return metl::nullopt;
  }
  return choice{at[1], at[2], at[3], get<std::uint32_t>(at + 4)};
}

std::size_t newest_choice() {
  const metl::optional<choice> a = read_choice(0);
  const metl::optional<choice> b = read_choice(1);
  return b.has_value() && (!a.has_value() || b->number > a->number) ? 1 : 0;
}

// The newest record stays until the new one is complete.
bool write_choice(choice next) {
  const std::size_t sector = 1 - newest_choice();
  for (int tries = 0; tries < 3 && g_flash.powered; ++tries) {
    g_flash.unlocked = true;
    unit data{0xC7, next.run, next.good, next.tries};
    put(&data[4], next.number + 1);
    const std::uint16_t crc = metl::crc16(data.data(), kUnit);
    g_flash.erase(kRecords + sector);
    g_flash.program((kRecords + sector) * kSectorSize, data);
    data.fill(0);
    put(&data[0], crc);
    g_flash.program((kRecords + sector) * kSectorSize + kUnit, data);
    g_flash.unlocked = false;
    const metl::optional<choice> back = read_choice(sector);
    if (back.has_value() && back->number == next.number + 1) {
      return g_flash.powered;
    }
  }
  return false;
}

// ---- Unpacking
// -------------------------------------------------------------------------------------------------

// 0: the end. 1..127: so many bytes follow. 128..255: the next byte, 3 to 130 times.
template <typename Output>
class unpacker : public metl::coro::protothread {
 public:
  explicit unpacker(Output& to) : to_(to) {}

  void take(std::uint8_t byte) {
    byte_ = byte;
    fresh_ = true;
    static_cast<void>(run());
  }

  bool run() noexcept {
    METL_PT_BEGIN();
    METL_PT_WAIT_UNTIL(next(control_));
    while (control_ != 0) {
      if (control_ < 128) {
        for (left_ = control_; left_ > 0; --left_) {
          METL_PT_WAIT_UNTIL(next(value_));
          to_.write(value_);
        }
      } else {
        METL_PT_WAIT_UNTIL(next(value_));
        for (left_ = control_ - 125; left_ > 0; --left_) {
          to_.write(value_);
        }
      }
      METL_PT_WAIT_UNTIL(next(control_));
    }
    METL_PT_END();
  }

 private:
  bool next(std::uint8_t& to) {
    if (!fresh_) {
      return false;
    }
    fresh_ = false;
    to = byte_;
    return true;
  }

  Output& to_;
  std::uint8_t byte_ = 0;
  bool fresh_ = false;
  std::uint8_t control_ = 0;
  std::uint8_t value_ = 0;
  int left_ = 0;
};

// ---- One update
// ---------------------------------------------------------------------------------------------------

int g_sessions = 0;

class session : public metl::coro::protothread {
 public:
  session(std::size_t slot, std::uint32_t version) : slot_(slot), version_(version), unpack_(*this) {
    ++g_sessions;
  }
  ~session() { --g_sessions; }

  std::uint16_t wanted = 0;  // the next packet; 0 while the slot is erased
  bool failed = false;

  bool run() noexcept {
    METL_PT_BEGIN();
    for (sector_ = 0; sector_ < kSlotSectors; ++sector_) {
      g_flash.unlocked = true;
      g_flash.erase(slot_ * kSlotSectors + sector_);
      g_flash.unlocked = false;
      METL_PT_YIELD();
    }
    wanted = 1;
    METL_PT_WAIT_UNTIL(failed || unpack_.is_done());
    if (!failed) {
      while (filled_ != 0) {
        write(0);
      }
      failed = failed || written_ < kHeader || !whole(slot_);
    }
    METL_PT_END();
  }

  void take(metl::span<const std::uint8_t> data) {
    ++wanted;
    for (const std::uint8_t byte : data) {
      if (!failed && !unpack_.is_done()) {
        unpack_.take(byte);
      }
    }
  }

  void write(std::uint8_t byte) {
    if (failed || written_ + kUnit > kSlotSize) {
      failed = true;
      return;
    }
    unit_[filled_] = byte;
    if (++filled_ < kUnit) {
      return;
    }
    filled_ = 0;
    const std::size_t address = slot_ * kSlotSize + written_;
    g_flash.unlocked = true;
    g_flash.program(address, unit_);
    g_flash.unlocked = false;
    written_ += kUnit;
    failed = std::memcmp(&g_flash.bytes[address], unit_.data(), kUnit) != 0;
    if (written_ == kHeader) {
      const header h = read_header(slot_at(slot_));
      failed = failed || h.product != kProduct || h.version <= version_ || h.size > kSlotSize - kHeader;
    }
  }

 private:
  std::size_t slot_;
  std::uint32_t version_;
  std::size_t sector_ = 0;
  unpacker<session> unpack_;
  unit unit_{};
  std::size_t filled_ = 0;
  std::size_t written_ = 0;
};

// ---- The device: from a start to the next one
// -------------------------------------------------------------------------

enum class packet_kind : std::uint8_t { data, start };
constexpr std::uint16_t kFailed = 0xFFFF;

volatile bool g_answered = false;
volatile std::uint16_t g_answer = 0;

metl::arena_allocator<640> g_arena;  // memory that only an update needs

class device {
 public:
  bool confirmed_now = false;

  // The boot loader. False when the power failed.
  bool boot() {
    choice_ = read_choice(newest_choice()).value();
    if (choice_.on_trial()) {
      if (choice_.tries == 3 || !whole(choice_.run)) {
        choice_.run = choice_.good;
        choice_.tries = 0;
      } else {
        ++choice_.tries;
      }
      if (!store()) {
        return false;
      }
    }
    started_ = g_ms;
    return true;
  }

  std::size_t slot() const { return choice_.run; }
  bool on_trial() const { return choice_.on_trial(); }

  void run() {
    if (choice_.on_trial()) {
      if (g_ms - started_ > 50) {  // it works
        choice_.good = choice_.run;
        choice_.tries = 0;
        confirmed_now = store();
      }
      return;
    }
    receive();
    if (session_ == nullptr || !session_->run()) {
      return;
    }
    const bool failed = session_->failed;
    end_session();
    if (failed) {
      answer(kFailed);
      return;
    }
    choice_.run = static_cast<std::uint8_t>(1 - choice_.good);
    choice_.tries = 0;
    static_cast<void>(store());
    g_restart = true;
  }

 private:
  bool store() {
    const bool stored = write_choice(choice_);
    ++choice_.number;
    return stored;
  }

  void end_session() {
    session_ = nullptr;
    g_arena.reset();
    CHECK_EQ(g_sessions, 0);
    CHECK_EQ(g_arena.used(), 0u);
  }

  static void answer(std::uint16_t what) {
    g_answer = what;
    g_answered = true;
  }

  void receive() {
    if (g_receiver.count < kPacket) {
      if (g_receiver.count != 0 && g_ms - g_receiver.last > kGap) {
        g_receiver.count = 0;  // a byte was lost
      }
      return;
    }
    // Copied, so that the next packet can come while this one is written to flash.
    const auto before = g_arena.mark();
    const std::size_t used = g_arena.used();
    auto* const packet = static_cast<std::uint8_t*>(g_arena.try_allocate(kPacket, 1));
    CHECK(packet != nullptr);
    for (std::size_t i = 0; i < kPacket; ++i) {
      packet[i] = g_receiver.bytes[i];
    }
    g_receiver.count = 0;
    const bool intact = metl::crc16(packet, kPacket - 2) == get<std::uint16_t>(packet + kPacket - 2);
    const auto number = get<std::uint16_t>(packet);
    const auto kind = static_cast<packet_kind>(packet[2]);
    if (intact && kind == packet_kind::data) {
      take(number, metl::span<const std::uint8_t>(packet + 4, packet[3]));
    }
    g_arena.rewind(before);
    CHECK_EQ(g_arena.used(), used);
    if (intact && kind == packet_kind::start) {
      start();
    }
  }

  void start() {
    if (session_ != nullptr) {
      if (session_->wanted <= 1) {
        if (session_->wanted == 1) {
          answer(1);
        }
        return;  // the same start again
      }
      end_session();  // a new sender
    }
    session_ = g_arena.try_emplace<session>(std::size_t{1} - choice_.good,
                                            read_header(slot_at(choice_.good)).version);
    CHECK(session_ != nullptr);
  }

  void take(std::uint16_t number, metl::span<const std::uint8_t> data) {
    if (session_ == nullptr) {
      answer(kFailed);
      return;
    }
    if (session_->wanted == 0) {
      return;
    }
    if (number == session_->wanted) {
      session_->take(data);
    }
    answer(session_->wanted);
  }

  choice choice_;
  session* session_ = nullptr;
  std::uint32_t started_ = 0;
};

// ---- The model: images and the sender
// ---------------------------------------------------------------------------------

constexpr std::uint16_t program_size(std::uint32_t version) {
  return static_cast<std::uint16_t>(500 + version * 197 % 1500);
}

// Long runs and wild bytes, as in real programs.
constexpr std::uint8_t program_byte(std::uint32_t version, std::size_t i) {
  const auto block = static_cast<std::uint32_t>(i / 48);
  if ((block * 7 + version) % 3 == 0) {
    return static_cast<std::uint8_t>(block * 5);
  }
  return static_cast<std::uint8_t>(((static_cast<std::uint32_t>(i) + version * 4099u) * 2654435761u) >> 23);
}

constexpr bool hangs(std::uint32_t version) {
  return version % 5 == 3;
}

enum class wrong { nothing, damaged, product, old, large, count };

using image = std::array<std::uint8_t, kSlotSize>;

image g_image;  // the model works on one at a time

// The size of the image.
std::size_t make_image(image& to, std::uint32_t version, wrong what = wrong::nothing) {
  const std::uint16_t size = program_size(version);
  to.fill(0);
  for (std::size_t i = 0; i < size; ++i) {
    to[kHeader + i] = program_byte(version, i);
  }
  put(&to[0], what == wrong::product ? kProduct + 1 : kProduct);
  put(&to[4], what == wrong::old ? std::uint32_t{1} : version);
  put(&to[8], what == wrong::large ? static_cast<std::uint16_t>(kSlotSize) : size);
  put(&to[10], metl::crc16(&to[kHeader], size));
  if (what == wrong::damaged) {
    to[kHeader + g_dice.below(size)] ^= static_cast<std::uint8_t>(1u << g_dice.below(8));
  }
  return kHeader + size;
}

class sender {
 public:
  std::uint32_t again = 0;
  std::uint32_t failures = 0;

  void load(std::uint32_t version, wrong what) {
    pack(g_image, make_image(g_image, version, what));
    restart();
    failures = 0;
  }
  void stop() { active_ = false; }
  void restart() {
    active_ = true;
    number_ = 0;
    sent_ = 0;
    waiting_ = false;
    prepare();
  }

  void step() {
    if (!active_) {
      return;
    }
    if (waiting_) {
      wait();
      return;
    }
    for (int i = 0; i < 6 && sent_ < kPacket; ++i, ++sent_) {
      if (sent_ == lost_byte_) {
        continue;
      }
      g_line = static_cast<std::uint8_t>(packet_[sent_] ^ (sent_ == damaged_byte_ ? 0x10u : 0u));
      board::raise(kReceive);
    }
    if (sent_ == kPacket) {
      if (twice_) {
        twice_ = false;
        sent_ = 0;
        return;
      }
      waiting_ = true;
      since_ = g_ms;
    }
  }

 private:
  void wait() {
    if (g_answered) {
      g_answered = false;
      if (g_dice.percent(4)) {
        return;  // the answer was lost
      }
      const std::uint16_t answer = g_answer;
      if (answer == kFailed) {
        ++failures;
        number_ = 0;
      } else {
        again += answer <= number_ ? 1u : 0u;
        number_ = answer;
      }
    } else if (g_ms - since_ < 40) {
      return;
    } else {
      ++again;
    }
    sent_ = 0;
    waiting_ = false;
    prepare();
  }

  void prepare() {
    std::uint16_t number = number_;
    if (number > 1 && g_dice.percent(2)) {
      number = static_cast<std::uint16_t>(g_dice.percent(50) ? number + 1 : number - 1);  // the wrong one
    }
    packet_.fill(0);
    put(&packet_[0], number);
    packet_[2] = static_cast<std::uint8_t>(number == 0 ? packet_kind::start : packet_kind::data);
    if (number != 0) {
      const std::size_t from = (std::size_t{number} - 1) * kData;
      std::size_t used = from < size_ ? size_ - from : 0;
      used = used < kData ? used : kData;
      packet_[3] = static_cast<std::uint8_t>(used);
      for (std::size_t i = 0; i < used; ++i) {
        packet_[4 + i] = packed_[from + i];
      }
    }
    put(&packet_[kPacket - 2], metl::crc16(packet_.data(), kPacket - 2));
    lost_byte_ = g_dice.percent(3) ? g_dice.below(kPacket) : kPacket;
    damaged_byte_ = g_dice.percent(3) ? g_dice.below(kPacket) : kPacket;
    twice_ = g_dice.percent(3);
  }

  void pack(const image& raw, std::size_t size) {
    size_ = 0;
    for (std::size_t i = 0; i < size;) {
      std::size_t same = 1;
      while (i + same < size && same < 130 && raw[i + same] == raw[i]) {
        ++same;
      }
      if (same >= 3) {
        packed_[size_++] = static_cast<std::uint8_t>(same + 125);
        packed_[size_++] = raw[i];
        i += same;
        continue;
      }
      const std::size_t length_at = size_++;
      std::size_t length = 0;
      while (i < size && length < 127 && !(i + 2 < size && raw[i] == raw[i + 1] && raw[i] == raw[i + 2])) {
        packed_[size_++] = raw[i++];
        ++length;
      }
      packed_[length_at] = static_cast<std::uint8_t>(length);
    }
    packed_[size_++] = 0;
  }

  std::array<std::uint8_t, kSlotSize + kSlotSize / 16> packed_{};
  std::size_t size_ = 0;
  std::array<std::uint8_t, kPacket> packet_{};
  std::uint16_t number_ = 0;
  std::size_t sent_ = 0;
  std::size_t lost_byte_ = kPacket;
  std::size_t damaged_byte_ = kPacket;
  bool twice_ = false;
  bool active_ = false;
  bool waiting_ = false;
  std::uint32_t since_ = 0;
};

// ---- The model: a device in the field
// ----------------------------------------------------------------------------------

class field {
 public:
  std::uint32_t confirmed = 1;  // the version that works
  std::uint32_t starts = 0;
  std::uint32_t power_failures = 0;
  std::uint32_t went_back = 0;
  std::uint32_t faded = 0;
  std::uint32_t refused = 0;
  std::uint32_t installed = 0;
  sender line;

  // As it leaves the factory.
  void make() {
    g_flash.bytes.fill(0xFF);
    const std::size_t size = make_image(g_image, 1);
    g_flash.powered = true;
    g_flash.fail_at = 0;
    for (std::size_t i = 0; i < size; ++i) {
      g_flash.bytes[i] = g_image[i];
    }
    CHECK(write_choice({}));
    confirmed = 1;
  }

  // Returns when the update is installed, refused or taken back.
  void update(std::uint32_t version, wrong what, std::uint32_t fail_after, bool fades = false) {
    line.load(version, what);
    g_flash.fail_at = fail_after == 0 ? 0 : g_flash.steps + fail_after;
    bool tried = false;
    for (int i = 0; i < 12; ++i) {
      g_flash.powered = true;
      if (tried) {
        line.stop();
      } else {
        line.restart();
      }
      cycle(version, what, tried);
      power_failures += g_flash.powered ? 0u : 1u;
      if (fades && !tried && g_restart && g_flash.powered) {
        fades = false;
        fade(version);  // the old program must start, and the update is sent again
      }
      if (confirmed == version) {
        ++installed;
        CHECK(what == wrong::nothing);
        return;
      }
      if (line.failures > 0 && what != wrong::nothing) {
        ++refused;
        return;
      }
      if (tried && runs_ == confirmed) {
        ++went_back;
        CHECK(hangs(version));
        return;
      }
    }
    CHECK(false);  // no end
  }

 private:
  // The new program was stored well, and loses a bit before it is started.
  void fade(std::uint32_t version) {
    for (std::size_t slot = 0; slot < 2; ++slot) {
      const header h = read_header(slot_at(slot));
      if (h.version != version || !whole(slot)) {
        continue;
      }
      std::size_t at = g_dice.below(static_cast<std::uint32_t>(h.size));
      while (slot_at(slot)[kHeader + at] == 0) {
        at = (at + 1) % h.size;
      }
      auto& byte =
          g_flash.bytes[static_cast<std::size_t>(slot_at(slot) - g_flash.bytes.data()) + kHeader + at];
      byte = static_cast<std::uint8_t>(byte & (byte - 1));
      ++faded;
    }
  }

  void cycle(std::uint32_t version, wrong what, bool& tried) {
    g_restart = false;
    g_hungry = 0;
    g_receiver.count = 0;
    g_answered = false;
    g_arena.reset();
    device d;
    if (!d.boot()) {
      return;
    }
    ++starts;
    check_started(d.slot(), version, d.on_trial());
    if (tried && runs_ == confirmed) {
      return;
    }
    tried = tried || runs_ == version;
    for (int ms = 0; ms < 40000 && g_flash.powered && !g_restart; ++ms) {
      board::raise(kTick);
      line.step();
      if (!hangs(runs_)) {
        d.run();
        g_hungry = 0;
      }
      if (d.confirmed_now) {
        CHECK(!hangs(runs_));
        confirmed = runs_;
        return;
      }
      if (line.failures > 0 && what != wrong::nothing) {
        return;
      }
    }
    CHECK(!g_flash.powered || g_restart);
  }

  void check_started(std::size_t slot, std::uint32_t version, bool on_trial) {
    runs_ = read_header(slot_at(slot)).version;
    CHECK(runs_ == confirmed || runs_ == version);
    const std::size_t size = make_image(g_image, runs_);
    CHECK(std::memcmp(g_image.data(), slot_at(slot), size) == 0);
    if (!on_trial) {
      CHECK(runs_ >= confirmed);
      CHECK(!hangs(runs_));
      confirmed = runs_;  // the power failed right after the last write
    }
  }

  std::uint32_t runs_ = 1;
};

}  // namespace

int main() {
  std::printf("firmware_update_test: seed %lu\n", static_cast<unsigned long>(METL_SCENARIO_SEED));
  // The watchdog's interrupt looks at its counter, so a timer may raise it as well.
  board::start({&on_watchdog, &on_receive, &on_tick}, 1u << kWatchdog);
  g_flash.weak_one_in = 3000;
  static field f;

  // The same update again and again, and the power fails one step later each time.
  std::uint32_t steps = 0;
  for (std::uint32_t failures = 1; failures != 0;) {
    f.make();
    failures = f.power_failures;
    f.update(2, wrong::nothing, ++steps);
    failures = f.power_failures - failures;
  }
  CHECK(steps > 100u);

  f.make();
  for (std::uint32_t version = 2; version < 60; ++version) {
    const wrong what = g_dice.percent(40)
                           ? static_cast<wrong>(g_dice.below(static_cast<std::uint32_t>(wrong::count)))
                           : wrong::nothing;
    f.update(version, what, g_dice.percent(40) ? 1 + g_dice.below(400) : 0, version % 8 == 0);
  }
  board::stop();

  CHECK(f.went_back > 0u);
  CHECK(f.faded > 0u);
  CHECK(f.refused > 0u);
  CHECK(f.line.again > 100u);
  std::printf(
      "  %lu starts; installed %lu, refused %lu, went back %lu, power failed %lu, sent again %lu, faded "
      "%lu\n",
      static_cast<unsigned long>(f.starts),
      static_cast<unsigned long>(f.installed),
      static_cast<unsigned long>(f.refused),
      static_cast<unsigned long>(f.went_back),
      static_cast<unsigned long>(f.power_failures),
      static_cast<unsigned long>(f.line.again),
      static_cast<unsigned long>(f.faded));
  return metl_test::exit_code();
}
