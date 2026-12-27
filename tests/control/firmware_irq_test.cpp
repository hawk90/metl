// A small firmware with real interrupts: do METL's parts hold together?
//
// The other target tests check one type each. This one is built like a product. Two
// peripherals interrupt at rates that never line up, the second with the higher
// priority, so interrupts nest. The main loop drains their queues, checks frames,
// drives a state machine, runs what is due and then sleeps with WFI until the next
// deadline. Used together: spsc_queue, spsc_byte_ring, guarded, irq_lock,
// tick_extender, deadline_scheduler, fsm, crc16, delegate and the assert handler.
//
// Four parts:
//
//   1. The sleep race. An interrupt lands between the last look at the queue and the
//      sleep instruction. The control looks with interrupts enabled and sleeps
//      through the work; it comes first, because without it part 2 proves nothing.
//   2. The same moment with interrupts masked: WFI returns at once. And the same
//      with metl::wait_for_event(), which needs no mask.
//   3. The firmware runs for about 1.5 s.
//   4. A check fails on purpose. The assert handler keeps a record and resets the
//      core, and the restarted program reports the result.
//
// No CHECK depends on how fast the host is. Data is checked by content and order,
// and "slept through it" by which interrupt ended the sleep.
//
// What QEMU does not show: caches, DMA, bus timing, power, a second core, and an
// interrupt between any two instructions (QEMU takes them between blocks of code).
//
// Target-only, like irq_masking_test, and for the CMSDK timers of the mps2 boards
// that tools/target/run_qemu_tests.py uses. A host and ARMv6-M report a skip.

#include "metl_check.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <metl/assert.hpp>
#include <metl/coro/deadline_scheduler.hpp>
#include <metl/crc16.hpp>
#include <metl/delegate.hpp>
#include <metl/fsm.hpp>
#include <metl/lock.hpp>
#include <metl/spsc_byte_ring.hpp>
#include <metl/spsc_queue.hpp>
#include <metl/tick_extender.hpp>
#include <metl/wait.hpp>

#if defined(__ARM_ARCH_6M__)
#define METL_IRQ_TEST_HAS_VTOR 0
#else
#define METL_IRQ_TEST_HAS_VTOR 1
#endif

#if METL_HAS_IRQ_MASKING && METL_IRQ_TEST_HAS_VTOR

namespace {

// ---- The board --------------------------------------------------------------------

volatile std::uint32_t& reg(std::uintptr_t address) noexcept {
  return *reinterpret_cast<volatile std::uint32_t*>(address);
}

constexpr std::uintptr_t kSysTick = 0xE000E010u;
constexpr std::uintptr_t kNvicEnable = 0xE000E100u;
constexpr std::uintptr_t kNvicPend = 0xE000E200u;
constexpr std::uintptr_t kNvicPriority = 0xE000E400u;
constexpr std::uintptr_t kVectorTable = 0xE000ED08u;
constexpr std::uintptr_t kResetControl = 0xE000ED0Cu;

// CMSDK APB timers: CTRL, VALUE, RELOAD, INTCLEAR.
constexpr std::uintptr_t kWakeTimer = 0x40000000u;
constexpr std::uintptr_t kSampleTimer = 0x40001000u;
constexpr std::uintptr_t kUartTimer = 0x40002000u;  // the SP804-like dual timer
constexpr unsigned kWakeIrq = 8;
constexpr unsigned kSampleIrq = 9;
constexpr unsigned kUartIrq = 10;

constexpr std::uint32_t kTicksPerMs = 25000;  // 25 MHz

void barrier() noexcept {
  __asm__ __volatile__("dsb\n\tisb" ::: "memory");
}

using clock_type = metl::tick_extender<24>;
using tick = clock_type::tick_type;

clock_type g_clock;

// SysTick counts down through its whole 24 bits.
std::uint32_t read_counter() noexcept {
  return 0x00FFFFFFu - (reg(kSysTick + 8) & 0x00FFFFFFu);
}

tick now() noexcept {
  return g_clock.now(&read_counter);
}

volatile bool g_wake_timer_fired = false;

void start_wake_timer(std::uint32_t ticks) noexcept {
  reg(kWakeTimer) = 0;
  reg(kWakeTimer + 12) = 1;
  g_wake_timer_fired = false;
  reg(kWakeTimer + 8) = ticks;
  reg(kWakeTimer + 4) = ticks;
  reg(kWakeTimer) = 0x9;  // interrupt, enable
}

void wake_handler() {
  reg(kWakeTimer) = 0;  // one shot
  reg(kWakeTimer + 12) = 1;
  barrier();  // or the interrupt could be taken a second time
  g_wake_timer_fired = true;
}

// ---- The interrupts and what they share with the main loop ----------------------------

struct sample {
  std::uint32_t sequence;
  std::uint32_t inverted;  // ~sequence: a half-written element is noticed
};

struct totals {
  std::uint32_t produced = 0;
  std::uint32_t dropped = 0;
  std::uint32_t both = 0;  // always produced + dropped
};

metl::spsc_queue<sample, 16> g_samples;
metl::guarded<totals> g_totals;

// Frames of 6 bytes: 0xA5, a 16-bit number and its complement's low byte, CRC-16.
constexpr std::size_t kFrameSize = 6;
metl::spsc_byte_ring<64> g_rx;
volatile std::uint32_t g_frames_sent = 0;
volatile std::uint32_t g_frames_lost = 0;

volatile std::uint32_t g_active_handlers = 0;
volatile std::uint32_t g_nested = 0;
volatile bool g_totals_locked = false;
volatile std::uint32_t g_ran_in_lock = 0;

void pend(unsigned irq) noexcept {
  reg(kNvicPend) = 1u << irq;
  barrier();
}

void sample_handler() {
  reg(kSampleTimer + 12) = 1;
  barrier();
  g_active_handlers = g_active_handlers + 1;
  g_totals.with([](totals& t) {
    g_totals_locked = true;
    // Now and then a byte arrives at this very moment. Its handler has the higher
    // priority and still must wait until `with` is over.
    if (reg(kUartTimer + 8) != 0 && t.both % 16 == 0) {
      pend(kUartIrq);
    }
    // The queue takes 16. A slow main loop loses samples, and they are counted.
    if (g_samples.try_push(sample{t.both, ~t.both})) {
      ++t.produced;
    } else {
      ++t.dropped;
    }
    ++t.both;
    g_totals_locked = false;
  });
  static_cast<void>(now());
  g_active_handlers = g_active_handlers - 1;
}

// The higher priority: this one interrupts sample_handler.
void uart_handler() {
  reg(kUartTimer + 12) = 1;
  barrier();
  if (g_active_handlers != 0) {
    g_nested = g_nested + 1;
  }
  if (g_totals_locked) {
    g_ran_in_lock = g_ran_in_lock + 1;
  }
  const std::uint32_t number = g_frames_sent + g_frames_lost;
  std::array<std::uint8_t, kFrameSize> frame{0xA5,
                                             static_cast<std::uint8_t>(number >> 8),
                                             static_cast<std::uint8_t>(number),
                                             static_cast<std::uint8_t>(~number),
                                             0,
                                             0};
  const std::uint16_t crc = metl::crc16(metl::span<const std::uint8_t>(frame.data(), 4));
  frame[4] = static_cast<std::uint8_t>(crc >> 8);
  frame[5] = static_cast<std::uint8_t>(crc);
  if (g_rx.writable_size() < kFrameSize) {
    g_frames_lost = g_frames_lost + 1;
    return;
  }
  // 64 is no multiple of 6, so frames cross the end of the buffer.
  std::size_t written = 0;
  while (written < kFrameSize) {
    const auto region = g_rx.writable_span();
    std::size_t n = 0;
    for (; n < region.size() && written < kFrameSize; ++n) {
      region[n] = std::byte{frame[written++]};
    }
    g_rx.commit_write(n);
  }
  g_frames_sent = g_frames_sent + 1;
}

void clock_handler() {
  static_cast<void>(now());  // SysTick wrapped
}

constexpr std::size_t kVectorCount = 16 + 32;
alignas(256) std::uint32_t g_vectors[kVectorCount];

void start_board() noexcept {
  const auto* existing =
      reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(reg(kVectorTable)));
  for (std::size_t i = 0; i < 16; ++i) {
    g_vectors[i] = existing[i];
  }
  const auto install = [](std::size_t vector, void (*handler)()) {
    g_vectors[vector] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(handler)) | 1u;
  };
  install(15, &clock_handler);
  install(16 + kWakeIrq, &wake_handler);
  install(16 + kSampleIrq, &sample_handler);
  install(16 + kUartIrq, &uart_handler);
  reg(kVectorTable) = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&g_vectors[0]));
  // One priority byte per interrupt; 8 to 11 share a register. The UART is urgent.
  reg(kNvicPriority + 8) = 0xC0u | (0x80u << 8) | (0x40u << 16);
  barrier();
  reg(kNvicEnable) = (1u << kWakeIrq) | (1u << kSampleIrq) | (1u << kUartIrq);
  reg(kSysTick + 4) = 0x00FFFFFFu;
  reg(kSysTick + 8) = 0;
  reg(kSysTick) = 0x7;  // processor clock, interrupt, enable
  __asm__ __volatile__("cpsie i" ::: "memory");
}

void wait_for_interrupt() noexcept {
  __asm__ __volatile__("dsb\n\twfi" ::: "memory");
}

// ---- Parts 1 and 2: an interrupt just before the core sleeps ------------------------------

enum class wait_with { wfi_unmasked, wfi_masked, event };

// Returns whether the wake-up timer had to end the sleep, with the work waiting.
bool slept_through(wait_with how, std::uint32_t timer_ticks) {
  sample received{};
  while (g_samples.try_pop(received)) {
  }
  start_wake_timer(timer_ticks);
  bool through = false;

  if (how == wait_with::wfi_masked) {
    const metl::scoped_lock<metl::irq_lock> masked;
    CHECK(g_samples.empty());
    pend(kSampleIrq);          // the worst moment
    CHECK(g_samples.empty());  // masked: it has not run
    wait_for_interrupt();
    through = g_wake_timer_fired;
  } else {
    CHECK(g_samples.empty());
    pend(kSampleIrq);
    CHECK(!g_samples.empty());  // it ran after the look at the queue
    if (how == wait_with::wfi_unmasked) {
      wait_for_interrupt();
    } else {
      metl::wait_for_event();
    }
    through = g_wake_timer_fired;
  }
  reg(kWakeTimer) = 0;
  CHECK(g_samples.try_pop(received));
  return through;
}

void check_sleep_race() {
  // The control may really sleep for its 20 ms. The others must not need their
  // timer, so it is far longer than any pause of the host.
  CHECK(slept_through(wait_with::wfi_unmasked, 20 * kTicksPerMs));
  CHECK(!slept_through(wait_with::wfi_masked, 5000 * kTicksPerMs));
  CHECK(!slept_through(wait_with::event, 5000 * kTicksPerMs));
}

// ---- Part 3: the firmware -------------------------------------------------------------------

enum class link_state { down, up };
enum class link_event { frame, silence };

struct device {
  using machine_type = metl::fsm<link_state, link_event, 3, 1, 1>;

  std::uint32_t next_sample = 0;
  std::uint32_t samples = 0;
  std::uint32_t next_frame = 0;
  std::uint32_t frames = 0;
  std::uint32_t frames_skipped = 0;
  std::uint32_t torn = 0;   // samples or totals seen half-written
  std::uint32_t bad = 0;    // frames that were not what was sent
  std::uint32_t order = 0;  // something arrived out of order
  std::uint32_t link_ups = 0;
  std::uint32_t link_downs = 0;
  std::uint32_t sleeps = 0;
  std::uint32_t slept_on_work = 0;  // went to sleep although something waited
  tick last_time = 0;

  void on_down(link_state) noexcept { ++link_downs; }
  void on_up(link_state) noexcept { ++link_ups; }
};

struct periodic {
  tick period;
  tick due;
  std::uint32_t runs = 0;
  std::uint32_t early = 0;
  int burst = 0;  // interrupts of each kind while one run keeps the main loop busy

  static metl::optional<tick> poll(void* self, tick at) noexcept {
    auto& task = *static_cast<periodic*>(self);
    ++task.runs;
    if (at < task.due) {
      ++task.early;
    }
    for (int i = 0; i < task.burst; ++i) {
      pend(kSampleIrq);
      if (reg(kUartTimer + 8) != 0) {
        pend(kUartIrq);
      }
    }
    task.due += task.period;
    return task.due;
  }
};

metl::coro::deadline_scheduler<4, tick> g_tasks;
device g_device;

const std::array<device::machine_type::transition_type, 3> kLink{{
    {link_state::down, link_event::frame, link_state::up, {}},
    {link_state::up, link_event::frame, link_state::up, {}},
    {link_state::up, link_event::silence, link_state::down, {}},
}};

void drain_samples(device& d) {
  sample s{};
  while (g_samples.try_pop(s)) {
    if (s.inverted != ~s.sequence) {
      ++d.torn;
    }
    if (s.sequence < d.next_sample) {
      ++d.order;
    }
    d.next_sample = s.sequence + 1;
    ++d.samples;
  }
}

template <typename Machine>
void drain_frames(device& d, Machine& link) {
  while (g_rx.readable_size() >= kFrameSize) {
    std::array<std::uint8_t, kFrameSize> frame{};
    std::size_t read = 0;
    while (read < kFrameSize) {
      const auto region = g_rx.readable_span();
      std::size_t n = 0;
      for (; n < region.size() && read < kFrameSize; ++n) {
        frame[read++] = std::to_integer<std::uint8_t>(region[n]);
      }
      g_rx.consume(n);
    }
    const auto crc = static_cast<std::uint16_t>((frame[4] << 8) | frame[5]);
    if (frame[0] != 0xA5 || crc != metl::crc16(metl::span<const std::uint8_t>(frame.data(), 4)) ||
        frame[3] != static_cast<std::uint8_t>(~frame[2])) {
      ++d.bad;
    }
    const std::uint32_t number = (std::uint32_t{frame[1]} << 8) | frame[2];
    d.frames_skipped += (number - d.next_frame) & 0xFFFFu;
    d.next_frame = (number + 1) & 0xFFFFu;
    ++d.frames;
    link.dispatch(link_event::frame);
  }
}

bool work_waits() noexcept {
  return !g_samples.empty() || g_rx.readable_size() >= kFrameSize;
}

void sleep_until_work(device& d) {
  const metl::optional<tick> next = g_tasks.next_deadline();
  const metl::scoped_lock<metl::irq_lock> masked;
  const tick at = now();
  if (work_waits() || (next.has_value() && *next <= at)) {
    return;
  }
  constexpr tick kLongest = tick{1} << 22;  // the clock wants a read in each 2^24
  const tick wait = next.has_value() && *next - at < kLongest ? *next - at : kLongest;
  start_wake_timer(static_cast<std::uint32_t>(wait));
  if (d.sleeps % 8 == 0) {
    pend(kSampleIrq);  // the worst moment again, now inside the real loop
  }
  if (work_waits()) {
    ++d.slept_on_work;
  }
  wait_for_interrupt();
  ++d.sleeps;
}

void check_firmware() {
  device& d = g_device;
  using hook = metl::delegate<void(link_state)>;
  const std::array<device::machine_type::state_hook_type, 1> entry{
      {{link_state::down, hook::bind<device, &device::on_down>(d)}}};
  const std::array<device::machine_type::state_hook_type, 1> exit{
      {{link_state::down, hook::bind<device, &device::on_up>(d)}}};
  device::machine_type link(link_state::down, kLink, entry, exit);

  // From here the sequence numbers of the samples count from what parts 1 and 2 used.
  d.next_sample = g_totals.with([](const totals& t) { return t.both; });
  const std::uint32_t first_sample = d.next_sample;
  const std::uint32_t dropped_before = g_totals.with([](const totals& t) { return t.dropped; });

  const tick start = now();
  periodic fast{3 * kTicksPerMs + 7, start + 3 * kTicksPerMs + 7};
  periodic slow{50 * kTicksPerMs, start + 50 * kTicksPerMs};
  slow.burst = 20;  // more than either queue holds
  g_tasks.schedule(&fast, &periodic::poll, fast.due);
  g_tasks.schedule(&slow, &periodic::poll, slow.due);

  // About 97 us and 1.37 ms: they drift through each other and through the tasks.
  reg(kSampleTimer + 8) = 2441;
  reg(kSampleTimer + 4) = 2441;
  reg(kSampleTimer) = 0x9;
  reg(kUartTimer) = 34283;
  reg(kUartTimer + 8) = 0xE2;  // enable, periodic, interrupt, 32 bits

  d.last_time = start;
  const tick stop_uart = start + 1000 * kTicksPerMs;
  const tick end = start + 1500 * kTicksPerMs;
  bool uart_on = true;
  tick at = start;
  while (at < end) {
    drain_samples(d);
    drain_frames(d, link);
    at = now();
    if (at < d.last_time) {
      ++d.order;
    }
    d.last_time = at;
    static_cast<void>(g_tasks.run_due(at));
    if (g_totals.with([](const totals& t) { return t.produced + t.dropped != t.both; })) {
      ++d.torn;
    }
    if (uart_on && at >= stop_uart) {
      reg(kUartTimer + 8) = 0;
      barrier();
      uart_on = false;
      drain_frames(d, link);
      link.dispatch(link_event::silence);
    }
    sleep_until_work(d);
  }
  reg(kSampleTimer) = 0;
  reg(kSampleTimer + 12) = 1;
  barrier();
  drain_samples(d);

  const totals t = g_totals.with([](const totals& all) { return all; });
  CHECK_EQ(d.torn, 0u);
  CHECK_EQ(d.order, 0u);
  CHECK_EQ(d.bad, 0u);
  CHECK_EQ(std::uint32_t{g_ran_in_lock}, 0u);
  // Every sample either arrived or was counted as dropped, and so did every frame.
  CHECK_EQ(d.samples + (t.dropped - dropped_before), t.both - first_sample);
  CHECK_EQ(d.frames, std::uint32_t{g_frames_sent});
  CHECK(d.frames_skipped <= g_frames_lost);
  CHECK_EQ(d.link_ups, 1u);
  CHECK_EQ(d.link_downs, 1u);
  CHECK_EQ(d.slept_on_work, 0u);
  CHECK_EQ(fast.early, 0u);
  CHECK_EQ(slow.early, 0u);
  // Tasks catch up after a pause of the host, so none of their runs is lost.
  CHECK(fast.runs >= 499);
  CHECK(slow.runs >= 29);
  // That it did run as described, or the zeros above mean little. The bursts alone
  // reach these counts, however rarely the emulated timers fire.
  CHECK(d.samples > 400);
  CHECK(d.frames > 100);
  CHECK(d.sleeps > 10);
  CHECK(g_nested > 10);
  CHECK(t.dropped != dropped_before);
  CHECK(g_frames_lost != 0);

  std::printf("  %lu samples (%lu dropped), %lu frames (%lu lost), %lu nested interrupts, %lu sleeps\n",
              static_cast<unsigned long>(d.samples),
              static_cast<unsigned long>(t.dropped - dropped_before),
              static_cast<unsigned long>(d.frames),
              static_cast<unsigned long>(g_frames_lost),
              static_cast<unsigned long>(g_nested),
              static_cast<unsigned long>(d.sleeps));
}

// ---- Part 4: a failed check, a reset, a report -------------------------------------------------

// Memory that a reset leaves alone: the middle of the board's 4 MiB, far from the
// program at the start and from the stack at the end.
constexpr std::uintptr_t kRecord = 0x20300000u;
constexpr std::uint32_t kRecordValid = 0x4D45544Cu;

void on_failure(const char*, const char*, int line) noexcept {
  static_cast<void>(metl::irq_lock::lock());
  reg(kRecord + 4) = static_cast<std::uint32_t>(line);
  reg(kRecord + 8) = static_cast<std::uint32_t>(metl_test::failure_count());
  reg(kRecord) = kRecordValid;
  barrier();
  reg(kResetControl) = 0x05FA0004u;  // SYSRESETREQ
  barrier();
  for (;;) {
  }
}

int run_until_reset() {
  start_board();
  check_sleep_race();
  check_firmware();

  static_cast<void>(metl::set_assert_handler(&on_failure));
  metl::delegate<void()> never_set;
  never_set();  // checked at every hardening level
  std::printf("  the failed check did not reach the handler\n");
  return 1;
}

}  // namespace

#endif  // METL_HAS_IRQ_MASKING && METL_IRQ_TEST_HAS_VTOR

int main() {
#if !METL_HAS_IRQ_MASKING
  return metl_test::skip("firmware_irq_test", "METL_HAS_IRQ_MASKING == 0");
#elif !METL_IRQ_TEST_HAS_VTOR
  return metl_test::skip("firmware_irq_test", "ARMv6-M has no VTOR; see irq_masking_test");
#else
  if (reg(kRecord) != kRecordValid) {
    return run_until_reset();
  }
  reg(kRecord) = 0;
  const std::uint32_t failures = reg(kRecord + 8);
  CHECK(reg(kRecord + 4) != 0);
  CHECK_EQ(failures, 0u);          // those before the reset; their lines are printed above
  CHECK_EQ(g_device.samples, 0u);  // it really started again
  std::printf("firmware_irq_test: restarted after a failed check, line %lu of delegate.hpp\n",
              static_cast<unsigned long>(reg(kRecord + 4)));
  return metl_test::exit_code();
#endif
}
