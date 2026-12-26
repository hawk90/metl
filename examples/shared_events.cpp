// shared_events.cpp
//
// State that an interrupt and the main loop both change, with
// metl::guarded<T, metl::irq_lock>, and a set of pending events walked with
// metl::bitset.
//
// A queue (examples/spsc_isr.cpp) suits data where every item counts. Here only
// the latest state matters: which events are pending, and how often each came.
// Two members change together, so the rule to keep is
//
//     an event is pending exactly when its count is not zero
//
// Making each member atomic would not keep it: the interrupt can fire between
// the two updates. The whole step has to be one critical section, and guarded
// makes that the only way in: there is no get(), only with().
//
// Keep the section short, because interrupts are masked for all of it. The main
// loop therefore takes a copy inside, and does the slow work outside.
//
// On Cortex-M irq_lock masks interrupts and restores the previous state, so a
// section inside another one does not switch them back on early. On a PC it
// masks nothing; this program calls its "interrupts" from main() instead.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include <metl/bitset.hpp>
#include <metl/lock.hpp>

namespace {

enum class event : std::uint8_t { button, uart_rx, adc_done, low_battery };
constexpr std::size_t kEvents = 4;

struct event_state {
  metl::bitset<kEvents> pending;
  std::array<std::uint16_t, kEvents> count{};
};

metl::guarded<event_state, metl::irq_lock> g_events;

// Called from any interrupt.
void raise(event e) {
  const auto i = static_cast<std::size_t>(e);
  g_events.with([i](event_state& s) {
    s.pending.set(i);
    ++s.count[i];
  });
}

// Called from the main loop: takes everything that is pending and clears it, as
// one step. An event raised after this belongs to the next call; none is lost.
event_state take_events() {
  return g_events.with([](event_state& s) {
    const event_state taken = s;
    s = event_state{};
    return taken;
  });
}

bool consistent(const event_state& s) {
  for (std::size_t i = 0; i < kEvents; ++i) {
    if (s.pending.test(i) != (s.count[i] != 0)) {
      return false;
    }
  }
  return true;
}

}  // namespace

int main() {
  if (take_events().pending.any()) {
    return 1;  // nothing has been raised yet
  }

  raise(event::uart_rx);
  raise(event::low_battery);
  raise(event::uart_rx);

  const event_state first = take_events();
  raise(event::button);  // arrives while the main loop works on `first`

  // Visit the pending events only, lowest number first. The number is the
  // priority: put the urgent ones first in the enum.
  std::array<std::size_t, kEvents> order{};
  std::size_t handled = 0;
  for (std::size_t i = first.pending.find_first_set(); i < kEvents; i = first.pending.find_next_set(i + 1)) {
    std::printf("shared_events: event %u came %u time(s)\n",
                static_cast<unsigned>(i),
                static_cast<unsigned>(first.count[i]));
    order[handled++] = i;
  }

  // ---- Self-checks ----------------------------------------------------------
  if (handled != 2 || order[0] != static_cast<std::size_t>(event::uart_rx) ||
      order[1] != static_cast<std::size_t>(event::low_battery)) {
    return 2;
  }
  if (!consistent(first) || first.count[order[0]] != 2 || first.count[order[1]] != 1) {
    return 3;
  }

  // The late event was kept for the next round, and only that one.
  const event_state second = take_events();
  if (!consistent(second) || second.pending.count() != 1 ||
      !second.pending.test(static_cast<std::size_t>(event::button))) {
    return 4;
  }
  return take_events().pending.none() ? 0 : 5;
}
