// The black box of a vehicle: what happened in the moments before and after a crash, kept
// in flash, and a journal of the trips.
//
//   1 kHz sampling -> interrupt -> history in RAM -> 20 samples before and 12 after a crash
//   crash sensor   -> interrupt ------------------------^
//   main loop, by deadline: write crashes, write the journal, read the crashes back
//
// The first three crashes stay for ever, as the law wants it; the journal goes around in
// the sectors that hold no crash.
//
// What goes wrong: the power fails in the middle of a write or an erase, and first at
// every single step of a short trip; a sector is worn out and keeps a bit at zero,
// and now and then a write does not take; a
// second crash comes while the first is written; a fourth finds no place; the vehicle is
// parked for days, so the 32-bit clock wraps.
//
// The model reads the flash with code of its own, as the laboratory would, and knows
// every true sample. A record that the program has confirmed must be there, a record that
// is there must be true.

#include "board.hpp"
#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <metl/coro/deadline_scheduler.hpp>
#include <metl/crc32.hpp>
#include <metl/endian.hpp>
#include <metl/lock.hpp>
#include <metl/optional.hpp>
#include <metl/ring_buffer.hpp>
#include <metl/scope_exit.hpp>
#include <metl/span.hpp>
#include <metl/tick_extender.hpp>

namespace {

constexpr unsigned kCrash = 0;
constexpr unsigned kSample = 1;

dice g_dice(static_cast<std::uint32_t>(METL_SCENARIO_SEED));  // main loop only

// ---- The flash ------------------------------------------------------------------------------------

constexpr std::size_t kSectors = 8;
constexpr std::size_t kSectorSize = 1024;
constexpr std::size_t kUnit = 8;  // written at once, and only once after an erase

using unit = std::array<std::uint8_t, kUnit>;

class flash {
 public:
  std::array<std::uint8_t, kSectors * kSectorSize> bytes{};
  bool powered = true;
  bool unlocked = false;
  std::uint32_t steps = 0;
  std::uint32_t fail_at = 0;  // the power fails in this step; 0 for never
  std::size_t worn_sector = kSectors;

  void program(std::size_t address, const unit& data) {
    if (!begin()) {
      return;
    }
    CHECK_EQ(address % kUnit, 0u);
    const bool weak = g_dice.below(300) == 0;  // now and then a write does not take
    for (std::size_t i = 0; i < kUnit; ++i) {
      std::uint8_t& cell = bytes[address + i];
      CHECK_EQ(cell, 0xFF);  // it was erased, and not written since
      std::uint8_t cleared = static_cast<std::uint8_t>(~data[i]);
      if (!powered || (weak && i == 3)) {
        cleared = static_cast<std::uint8_t>(cleared & g_dice.next());
      }
      cell = static_cast<std::uint8_t>(cell & ~cleared);
    }
    pass_time(g_dice.below(2));
  }

  void erase(std::size_t sector) {
    if (!begin()) {
      return;
    }
    for (std::size_t i = 0; i < kSectorSize; ++i) {
      std::uint8_t& cell = bytes[sector * kSectorSize + i];
      cell = static_cast<std::uint8_t>(powered ? 0xFF : cell | (g_dice.next() & g_dice.next()));
    }
    if (sector == worn_sector) {
      std::uint8_t& cell = bytes[sector * kSectorSize + 333];
      cell = static_cast<std::uint8_t>(cell & 0xF7);
    }
    pass_time(20);
  }

 private:
  bool begin() {
    CHECK(unlocked);
    if (!powered) {
      return false;
    }
    powered = ++steps != fail_at;
    return true;
  }
  static void pass_time(std::uint32_t ms) {
    for (; ms > 0; --ms) {
      board::raise(kSample);
    }
  }
};
flash g_flash;

// ---- Sampling ---------------------------------------------------------------------------------------

struct sample {
  std::uint32_t number;
  std::int16_t acceleration;
  std::uint16_t speed;
};

// The truth about a sample, for the sensor and for the check of what was stored.
constexpr sample true_sample(std::uint32_t number) {
  const std::uint32_t h = (number * 2654435761u) ^ (number >> 7);
  return {number, static_cast<std::int16_t>(h >> 16), static_cast<std::uint16_t>(h)};
}

constexpr std::uint32_t kAfter = 12;
constexpr std::size_t kHistory = 32;

struct crash_data {
  std::uint32_t at;     // the last sample before the crash
  std::uint32_t count;  // samples; fewer right after the start
  std::array<sample, kHistory> samples;
};

// The sampling interrupt fills a slot, the main loop empties it.
struct crash_slot {
  volatile bool full = false;
  crash_data data{};
};

metl::ring_buffer<sample, kHistory> g_history;  // sampling interrupt only
std::array<crash_slot, 2> g_crashes;
volatile std::uint32_t g_clock = 0;  // milliseconds, runs on in a parked vehicle
volatile std::uint32_t g_number = 0;
volatile std::uint32_t g_window = 0;  // samples still to come after a crash
volatile std::uint32_t g_crash_at = 0;
volatile std::uint32_t g_no_slot = 0;
volatile std::uint32_t g_same_crash = 0;
volatile std::uint32_t g_started_at = 0;
volatile std::uint32_t g_crash_in = 0;     // set by the model: samples until the next crash
volatile std::uint32_t g_crash_again = 0;  // and from that one to another

void on_crash() {
  if (g_window != 0) {
    g_same_crash = g_same_crash + 1;
    return;
  }
  g_crash_at = g_number;
  g_window = kAfter;
}

void on_sample() {
  g_clock = g_clock + 1;
  if (g_crash_in != 0) {
    g_crash_in = g_crash_in - 1;
    if (g_crash_in == 0) {
      g_crash_in = g_crash_again;
      g_crash_again = 0;
      board::raise(kCrash);
    }
  }
  const std::uint32_t number = g_number + 1;
  g_history.push_overwrite(true_sample(number));
  g_number = number;
  if (g_window == 0) {
    return;
  }
  g_window = g_window - 1;
  if (g_window != 0) {
    return;
  }
  for (crash_slot& slot : g_crashes) {
    if (!slot.full) {
      slot.data.at = g_crash_at;
      slot.data.count = static_cast<std::uint32_t>(g_history.size());
      std::size_t i = 0;
      for (const sample& s : g_history) {
        slot.data.samples[i++] = s;
      }
      slot.full = true;
      return;
    }
  }
  g_no_slot = g_no_slot + 1;
}

// ---- Records in flash ----------------------------------------------------------------------------------

// All numbers are big-endian: the reader in the laboratory is another machine.
//
//   sector:  "BBOX", sequence | CRC of these, 0
//   record:  magic, kind, units of payload, number | time | payload ... | CRC of all before, 0

constexpr std::uint16_t kMagic = 0x5AC3;
enum class kind : std::uint8_t { journal = 1, crash = 2 };
constexpr std::uint32_t kKeptCrashes = 3;
constexpr std::size_t kLargest = 1 + kHistory;  // units of payload

struct record {
  kind what;
  std::uint32_t number;
  std::uint64_t time;
  std::size_t units;  // the whole record
};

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

class log {
 public:
  std::uint32_t last_journal = 0;
  std::uint32_t crashes = 0;
  std::uint64_t last_time = 0;
  std::uint32_t written_again = 0;

  void mount() {
    for (std::size_t s = 0; s < kSectors; ++s) {
      sector& info = sectors_[s];
      const std::uint8_t* at = &g_flash.bytes[s * kSectorSize];
      info.used = has_header(s);
      if (!info.used) {
        continue;
      }
      info.sequence = get<std::uint32_t>(at + 4);
      if (info.sequence > sequence_) {
        sequence_ = info.sequence;
        current_ = s;
      }
      for (std::size_t u = 2; u < kUnitsInSector;) {
        const metl::optional<record> r = read(s, u);
        if (!r) {
          ++u;  // erased, or half written before the power failed
          continue;
        }
        u += r->units;
        last_time = r->time > last_time ? r->time : last_time;
        if (r->what == kind::crash) {
          info.keep = true;
          crashes = r->number > crashes ? r->number : crashes;
        } else {
          last_journal = r->number > last_journal ? r->number : last_journal;
        }
      }
    }
    // Behind the last unit that is not erased, whatever it holds.
    next_ = kUnitsInSector;
    while (current_ < kSectors && next_ > 2 && blank(current_, next_ - 1)) {
      --next_;
    }
  }

  // True when the record is in flash and was read back.
  bool append(kind what, std::uint32_t number, std::uint64_t time, metl::span<const std::uint8_t> payload) {
    const std::size_t units = payload.size() / kUnit + 3;
    for (int tries = 0; tries < 4 && g_flash.powered; ++tries) {
      if ((current_ == kSectors || next_ + units > kUnitsInSector) && !open_sector()) {
        return false;
      }
      const std::size_t sector_index = current_;
      const std::size_t first = next_;
      next_ += units;
      write(sector_index, first, what, number, time, payload);
      const metl::optional<record> back = read(sector_index, first);
      if (back.has_value() && back->number == number && back->what == what) {
        sectors_[sector_index].keep = sectors_[sector_index].keep || what == kind::crash;
        return true;
      }
      ++written_again;
    }
    return false;
  }

  // Every crash that this program counts can be read.
  std::uint32_t readable_crashes() const {
    std::uint32_t found = 0;
    for (std::size_t s = 0; s < kSectors; ++s) {
      for (std::size_t u = 2; sectors_[s].used && u < kUnitsInSector;) {
        const metl::optional<record> r = read(s, u);
        found += r && r->what == kind::crash ? 1u : 0u;
        u += r ? r->units : 1;
      }
    }
    return found;
  }

 private:
  static constexpr std::size_t kUnitsInSector = kSectorSize / kUnit;

  struct sector {
    bool used = false;
    bool keep = false;  // it holds a crash
    bool worn = false;
    std::uint32_t sequence = 0;
  };

  static bool has_header(std::size_t s) {
    const std::uint8_t* at = &g_flash.bytes[s * kSectorSize];
    return std::memcmp(at, "BBOX", 4) == 0 && metl::crc32(at, 8) == get<std::uint32_t>(at + 8);
  }

  static metl::optional<record> read(std::size_t s, std::size_t u) {
    const std::uint8_t* at = &g_flash.bytes[s * kSectorSize + u * kUnit];
    if (u + 3 > kUnitsInSector || get<std::uint16_t>(at) != kMagic) {
      return metl::nullopt;
    }
    const std::size_t units = std::size_t{at[3]} + 3;
    if (u + units > kUnitsInSector) {
      return metl::nullopt;
    }
    const std::size_t covered = (units - 1) * kUnit;
    if (metl::crc32(at, covered) != get<std::uint32_t>(at + covered)) {
      return metl::nullopt;
    }
    return record{static_cast<kind>(at[2]), get<std::uint32_t>(at + 4), get<std::uint64_t>(at + 8), units};
  }

  static bool blank(std::size_t s, std::size_t u) {
    for (std::size_t i = 0; i < kUnit; ++i) {
      if (g_flash.bytes[s * kSectorSize + u * kUnit + i] != 0xFF) {
        return false;
      }
    }
    return true;
  }

  static void write(std::size_t s,
                    std::size_t u,
                    kind what,
                    std::uint32_t number,
                    std::uint64_t time,
                    metl::span<const std::uint8_t> payload) {
    g_flash.unlocked = true;
    const auto lock_again = metl::make_scope_exit([]() noexcept { g_flash.unlocked = false; });
    std::size_t address = s * kSectorSize + u * kUnit;
    std::uint32_t crc = 0;
    const auto next = [&address, &crc](const unit& data) {
      crc = metl::crc32(data.data(), kUnit, {crc ^ 0xFFFFFFFFu, 0xFFFFFFFFu});
      g_flash.program(address, data);
      address += kUnit;
    };
    unit data{};
    put(&data[0], kMagic);
    data[2] = static_cast<std::uint8_t>(what);
    data[3] = static_cast<std::uint8_t>(payload.size() / kUnit);
    put(&data[4], number);
    next(data);
    put(&data[0], time);
    next(data);
    for (std::size_t i = 0; i < payload.size(); i += kUnit) {
      std::memcpy(data.data(), &payload[i], kUnit);
      next(data);
    }
    put(&data[0], crc);
    put(&data[4], std::uint32_t{0});
    g_flash.program(address, data);
  }

  // The oldest sector without a crash, or one that is not in use.
  std::size_t choose() const {
    std::size_t best = kSectors;
    for (std::size_t s = 0; s < kSectors; ++s) {
      const sector& info = sectors_[s];
      if (info.worn || info.keep || s == current_) {
        continue;
      }
      if (!info.used) {
        return s;
      }
      if (best == kSectors || info.sequence < sectors_[best].sequence) {
        best = s;
      }
    }
    return best;
  }

  bool open_sector() {
    for (std::size_t s = choose(); s != kSectors && g_flash.powered; s = choose()) {
      g_flash.unlocked = true;
      const auto lock_again = metl::make_scope_exit([]() noexcept { g_flash.unlocked = false; });
      sectors_[s] = {};
      g_flash.erase(s);
      bool clean = true;
      for (std::size_t u = 0; u < kUnitsInSector; ++u) {
        clean = clean && blank(s, u);
      }
      if (!clean) {
        sectors_[s].worn = true;
        continue;
      }
      unit data{};
      std::memcpy(data.data(), "BBOX", 4);
      put(&data[4], sequence_ + 1);
      const std::uint32_t crc = metl::crc32(data.data(), kUnit);
      g_flash.program(s * kSectorSize, data);
      put(&data[0], crc);
      put(&data[4], std::uint32_t{0});
      g_flash.program(s * kSectorSize + kUnit, data);
      if (!has_header(s)) {
        continue;
      }
      sectors_[s].used = true;
      sectors_[s].sequence = ++sequence_;
      current_ = s;
      next_ = 2;
      return g_flash.powered;
    }
    return false;
  }

  std::array<sector, kSectors> sectors_{};
  std::size_t current_ = kSectors;
  std::size_t next_ = 0;
  std::uint32_t sequence_ = 0;
};

// ---- What the model remembers, and how it reads the flash
// --------------------------------------------------

struct memory {
  std::array<crash_data, kKeptCrashes> crashes{};
  std::uint32_t confirmed_crashes = 0;
  std::uint32_t confirmed_journal = 0;
  std::uint64_t confirmed_time = 0;
  std::uint32_t refused = 0;
};
memory g_memory;

std::uint32_t slow_crc(const std::uint8_t* p, std::size_t n) {
  std::uint32_t crc = 0xFFFFFFFFu;
  while (n-- > 0) {
    crc ^= *p++;
    for (int i = 0; i < 8; ++i) {
      crc = (crc & 1u) != 0 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
  }
  return ~crc;
}

std::uint32_t big32(const std::uint8_t* p) {
  return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
}

void check_samples(const std::uint8_t* p) {
  const std::uint32_t at = big32(p);
  const std::uint32_t count = big32(p + 4);
  CHECK(count <= kHistory);
  CHECK(count > kAfter - 2);
  const std::uint32_t last = big32(p + 8 * count);
  CHECK(last - at >= kAfter - 1);
  CHECK(last - at <= kAfter + 1);
  for (std::uint32_t i = 0; i < count && i < kHistory; ++i) {
    const std::uint8_t* s = p + 8 + 8 * i;
    const sample want = true_sample(last - (count - 1 - i));
    CHECK_EQ(big32(s), want.number);
    CHECK_EQ(big32(s + 4), std::uint32_t{static_cast<std::uint16_t>(want.acceleration)} << 16 | want.speed);
  }
}

void laboratory() {
  constexpr std::uint32_t kJournalKept = 60;
  std::array<bool, kJournalKept> journal{};
  std::array<bool, kKeptCrashes + 1> crash{};
  for (std::size_t s = 0; s < kSectors; ++s) {
    const std::uint8_t* base = &g_flash.bytes[s * kSectorSize];
    if (std::memcmp(base, "BBOX", 4) != 0 || slow_crc(base, 8) != big32(base + 8)) {
      continue;
    }
    for (std::size_t u = 16; u + 24 <= kSectorSize;) {
      const std::uint8_t* r = base + u;
      const std::size_t size = std::size_t{r[3]} * 8 + 24;
      if (r[0] != 0x5A || r[1] != 0xC3 || u + size > kSectorSize ||
          slow_crc(r, size - 8) != big32(r + size - 8)) {
        u += 8;
        continue;
      }
      u += size;
      const std::uint32_t number = big32(r + 4);
      if (r[2] == 2) {
        CHECK(number >= 1u);
        CHECK(number <= kKeptCrashes);
        CHECK(number <= g_memory.confirmed_crashes + 1);
        if (number <= kKeptCrashes) {
          CHECK(!crash[number]);  // each one once
          crash[number] = true;
        }
        check_samples(r + 16);
      } else {
        CHECK(number <= g_memory.confirmed_journal + 1);
        CHECK_EQ(big32(r + 16), number * 7);
        if (g_memory.confirmed_journal - number < kJournalKept) {
          journal[g_memory.confirmed_journal - number] = true;
        }
      }
    }
  }
  for (std::uint32_t i = 1; i <= g_memory.confirmed_crashes; ++i) {
    CHECK(crash[i]);
  }
  for (std::uint32_t i = 0; i < kJournalKept && i < g_memory.confirmed_journal; ++i) {
    CHECK(journal[i]);
  }
}

// ---- The program
// ---------------------------------------------------------------------------------------------

class recorder {
 public:
  std::uint32_t crashes_written = 0;

  recorder() {
    log_.mount();
    CHECK(log_.last_journal >= g_memory.confirmed_journal);
    CHECK(log_.last_journal <= g_memory.confirmed_journal + 1);
    CHECK(log_.crashes >= g_memory.confirmed_crashes);
    CHECK(log_.last_time >= g_memory.confirmed_time);
    // The clock has 32 bits. The last record tells how often it had wrapped; the vehicle is
    // never parked for 49 days without a start.
    constexpr std::uint64_t kPeriod = std::uint64_t{1} << 32;
    base_ = log_.last_time / kPeriod * kPeriod;
    if (base_ + g_clock < log_.last_time) {
      base_ += kPeriod;
    }
    g_memory.confirmed_journal = log_.last_journal;
    g_memory.confirmed_crashes = log_.crashes;
    const std::uint64_t t = now();
    scheduler_.schedule(this, &poll<&recorder::write_crashes>, t);
    scheduler_.schedule(this, &poll<&recorder::write_journal>, t + kJournalEvery);
    scheduler_.schedule(this, &poll<&recorder::read_back>, t + 700);
  }
  recorder(const recorder&) = delete;
  recorder& operator=(const recorder&) = delete;

  void run() {
    scheduler_.run_due(now());
    CHECK(!g_flash.unlocked);
    CHECK_EQ(scheduler_.size(), 3u);
  }

  std::uint32_t written_again() const { return log_.written_again; }

 private:
  static constexpr std::uint64_t kJournalEvery = 100;
  using next_time = metl::optional<std::uint64_t>;

  std::uint64_t now() {
    return base_ + ticks_.now([] { return static_cast<std::uint32_t>(g_clock); });
  }

  template <next_time (recorder::*Step)(std::uint64_t)>
  static next_time poll(void* self, std::uint64_t now) noexcept {
    return (static_cast<recorder*>(self)->*Step)(now);
  }
  next_time write_crashes(std::uint64_t now) {
    for (crash_slot& slot : g_crashes) {
      if (!slot.full) {
        continue;
      }
      if (log_.crashes == kKeptCrashes) {
        ++g_memory.refused;
        slot.full = false;
        continue;
      }
      CHECK(slot.data.count != 0u);
      const std::uint32_t sampled = slot.data.samples[slot.data.count - 1].number - g_started_at;
      CHECK_EQ(slot.data.count, sampled < kHistory ? sampled : std::uint32_t{kHistory});
      std::array<std::uint8_t, kLargest * kUnit> payload{};
      put(&payload[0], slot.data.at);
      put(&payload[4], slot.data.count);
      for (std::size_t i = 0; i < slot.data.count; ++i) {
        const sample& s = slot.data.samples[i];
        put(&payload[8 + 8 * i], s.number);
        put(&payload[12 + 8 * i], static_cast<std::uint16_t>(s.acceleration));
        put(&payload[14 + 8 * i], s.speed);
      }
      if (log_.append(kind::crash, log_.crashes + 1, now, payload) && g_flash.powered) {
        ++log_.crashes;
        ++g_memory.confirmed_crashes;
        ++crashes_written;
        slot.full = false;
      }
    }
    return now + 5;
  }

  next_time write_journal(std::uint64_t now) {
    CHECK(now >= log_.last_time);
    CHECK(now >= due_);
    std::array<std::uint8_t, kUnit> payload{};
    put(&payload[0], (log_.last_journal + 1) * 7);
    if (log_.append(kind::journal, log_.last_journal + 1, now, payload) && g_flash.powered) {
      ++log_.last_journal;
      log_.last_time = now;
      ++g_memory.confirmed_journal;
      g_memory.confirmed_time = now;
    }
    due_ = now + kJournalEvery;
    return due_;
  }

  next_time read_back(std::uint64_t now) {
    CHECK_EQ(log_.readable_crashes(), log_.crashes);
    return now + 700;
  }

  log log_;
  metl::tick_extender<32, board::lock> ticks_;
  std::uint64_t base_ = 0;
  std::uint64_t due_ = 0;
  metl::coro::deadline_scheduler<3, std::uint64_t> scheduler_;
};

std::uint32_t g_written = 0;
std::uint32_t g_again = 0;
std::uint32_t g_power_failures = 0;

constexpr std::uint32_t kNoCrash = 0xFFFFFFFFu;

// From the key to the next one, or to the end of the power. With `crash_in` 0 the crashes
// come at random.
void trip(std::uint32_t ms, std::uint32_t fail_after, std::uint32_t crash_in, std::uint32_t again_in = 0) {
  {
    const metl::scoped_lock<board::lock> masked;  // the RAM of a new start
    g_history.clear();
    g_started_at = g_number;
    g_window = 0;
    g_crash_in = crash_in;
    g_crash_again = again_in;
    for (crash_slot& slot : g_crashes) {
      slot.full = false;
    }
  }
  g_flash.powered = true;
  g_flash.unlocked = false;
  g_flash.fail_at = fail_after == 0 ? 0 : g_flash.steps + fail_after;
  metl::optional<recorder> r;
  r.emplace();
  for (; ms > 0 && g_flash.powered; --ms) {
    board::raise(kSample);
    if (crash_in == 0 && g_dice.below(3000) == 0) {
      g_crash_in = 1 + g_dice.below(60);
    }
    r->run();
  }
  g_power_failures += g_flash.powered ? 0u : 1u;
  g_written += r->crashes_written;
  g_again += r->written_again();
  laboratory();
}

void new_vehicle() {
  g_flash.bytes.fill(0xFF);
  g_flash.worn_sector = kSectors;
  g_memory = {};
  g_clock = 0xFFFFFFFFu - 1000u * 60u * 60u * 24u * 5u;
}

}  // namespace

int main() {
  std::printf("black_box_test: seed %lu\n", static_cast<unsigned long>(METL_SCENARIO_SEED));
  board::start({&on_crash, &on_sample, nullptr}, 1u << kSample);

  // The same short trip in a new vehicle again and again, and the power fails one step
  // later each time: a crash, journal records, and the change to the next sector.
  std::uint32_t steps = 0;
  for (bool failed = true; failed;) {
    new_vehicle();
    trip(2100, 0, kNoCrash);
    trip(900, ++steps, 30);
    failed = !g_flash.powered;
    trip(300, 0, 30);  // and the next start must find everything
  }
  CHECK(steps > 70u);

  // Two crashes, the second one while the first is written.
  for (std::uint32_t gap = kAfter + 1; gap < 30; ++gap) {
    new_vehicle();
    trip(200, 0, 40, gap);
    CHECK_EQ(g_memory.confirmed_crashes, 2u);
  }
  CHECK_EQ(g_no_slot, 0u);

  // Sixty days with one vehicle, and one of its sectors wears out.
  new_vehicle();
  constexpr std::uint32_t kDay = 1000u * 60u * 60u * 24u;
  for (int i = 0; i < 24; ++i) {
    if (i == 8) {
      g_flash.worn_sector = g_dice.below(kSectors);
    }
    trip(2000 + g_dice.below(3000), g_dice.percent(60) ? 1 + g_dice.below(400) : 0, 0);
    g_clock = g_clock + kDay * 2 + g_dice.below(kDay);
  }
  board::stop();

  CHECK_EQ(g_memory.confirmed_crashes, kKeptCrashes);
  CHECK(g_memory.confirmed_time > (std::uint64_t{1} << 32));  // the clock has wrapped
  std::printf(
      "  power failed %lu times; crashes %lu, refused %lu, journal %lu, written again %lu, steps %lu\n",
      static_cast<unsigned long>(g_power_failures),
      static_cast<unsigned long>(g_written),
      static_cast<unsigned long>(g_memory.refused),
      static_cast<unsigned long>(g_memory.confirmed_journal),
      static_cast<unsigned long>(g_again),
      static_cast<unsigned long>(g_flash.steps));
  return metl_test::exit_code();
}
