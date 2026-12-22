// A dispatch reaches exactly the listeners it promises, whatever they do (#811).
//
// Four listeners each take one action when called: leave, remove another,
// clear, subscribe a new listener, end a listener object whose destructor
// unsubscribes it, dispatch again, or throw. Every combination runs, and a
// plain record of who is subscribed is compared with what the dispatcher does:
//
//   - a listener is called at most once per event, only if it was subscribed
//     when the event began and still is;
//   - one that was, and is still subscribed at the end, was called, unless a
//     listener threw first;
//   - size() matches the record at every call, and the next event works.
//
// The dispatcher holds delegates, which own nothing, so it never runs a
// listener's destructor by itself. One runs only when some listener ends an
// object, which is the case above.

#include "metl_check.hpp"

#include <cstddef>

#include <metl/delegate.hpp>
#include <metl/event_dispatcher.hpp>
#include <metl/optional.hpp>

namespace {

constexpr std::size_t kFirst = 4;      // subscribed before the event
constexpr std::size_t kListeners = 6;  // the rest are subscribed during it
constexpr std::size_t kCapacity = 5;

using dispatcher = metl::event_dispatcher<void(int), kCapacity>;

enum class action {
  nothing,
  leave,
  remove_next,
  remove_previous,
  clear,
  subscribe_new,
  leave_and_subscribe_new,
  end_next,
  dispatch_again,
#if !METL_NO_EXCEPTIONS
  throw_out,
#endif
  count
};
constexpr int kActions = static_cast<int>(action::count);

dispatcher& events() {
  static dispatcher d;
  return d;
}

int g_mistakes = 0;

struct listener {
  dispatcher::listener_id id;
  bool subscribed = false;
  bool acted = false;
  action what = action::nothing;

  void hear(int event);
  void join() {
    const metl::optional<dispatcher::listener_id> got =
        events().try_subscribe(dispatcher::delegate_type::bind<listener, &listener::hear>(*this));
    if (got.has_value()) {
      id = *got;
      subscribed = true;
    }
  }
  void leave() {
    g_mistakes += events().unsubscribe(id) == subscribed ? 0 : 1;
    subscribed = false;
  }
};

listener g_listeners[kListeners];

std::size_t subscribed_count() {
  std::size_t n = 0;
  for (const listener& l : g_listeners) {
    n += l.subscribed ? 1 : 0;
  }
  return n;
}

// Leaves when it ends, as a scoped subscription does.
struct scoped_leave {
  listener& who;
  explicit scoped_leave(listener& l) : who(l) {}
  scoped_leave(const scoped_leave&) = delete;
  scoped_leave& operator=(const scoped_leave&) = delete;
  ~scoped_leave() { who.leave(); }
};

constexpr int kEvents = 2 + static_cast<int>(kListeners);  // one nested event per listener at most
struct heard {
  bool at_start[kListeners];
  int calls[kListeners];
};
heard g_heard[kEvents];
int g_event_count = 0;

void send() {
  const int event = g_event_count++;
  heard& h = g_heard[event];
  for (std::size_t i = 0; i < kListeners; ++i) {
    h.at_start[i] = g_listeners[i].subscribed;
    h.calls[i] = 0;
  }
  events().dispatch(event);
  // Not reached when a listener throws: the rest of that event is lost.
  for (std::size_t i = 0; i < kListeners; ++i) {
    g_mistakes += h.at_start[i] && g_listeners[i].subscribed && h.calls[i] == 0 ? 1 : 0;
  }
}

void subscribe_new() {
  for (std::size_t i = kFirst; i < kListeners; ++i) {
    if (!g_listeners[i].subscribed) {
      const bool had_room = subscribed_count() < kCapacity;
      g_listeners[i].join();
      g_mistakes += g_listeners[i].subscribed == had_room ? 0 : 1;
      return;
    }
  }
}

void listener::hear(int event) {
  const auto me = static_cast<std::size_t>(this - &g_listeners[0]);
  heard& h = g_heard[event];
  ++h.calls[me];
  g_mistakes += subscribed && h.at_start[me] && h.calls[me] == 1 ? 0 : 1;
  g_mistakes += events().size() == subscribed_count() ? 0 : 1;
  if (acted) {
    return;
  }
  acted = true;
  listener& next = g_listeners[(me + 1) % kFirst];
  listener& previous = g_listeners[(me + kFirst - 1) % kFirst];
  switch (what) {
    case action::leave:
      leave();
      break;
    case action::remove_next:
      next.leave();
      break;
    case action::remove_previous:
      previous.leave();
      break;
    case action::clear:
      events().clear();
      for (listener& l : g_listeners) {
        l.subscribed = false;
      }
      break;
    case action::subscribe_new:
      subscribe_new();
      break;
    case action::leave_and_subscribe_new:
      leave();
      subscribe_new();
      break;
    case action::end_next: {
      const scoped_leave ends(next);
      break;
    }
    case action::dispatch_again:
      send();
      break;
#if !METL_NO_EXCEPTIONS
    case action::throw_out:
      throw 42;
#endif
    case action::nothing:
    case action::count:
      break;
  }
  g_mistakes += events().size() == subscribed_count() ? 0 : 1;
}

// Runs one combination of actions, one base-kActions digit per listener.
bool holds(int combination) {
  g_mistakes = 0;
  g_event_count = 0;
  events().clear();
  for (listener& l : g_listeners) {
    l = listener{};
  }
  for (std::size_t i = 0; i < kFirst; ++i) {
    g_listeners[i].what = static_cast<action>(combination % kActions);
    combination /= kActions;
    g_listeners[i].join();
  }
#if METL_NO_EXCEPTIONS
  send();
#else
  try {
    send();
  } catch (int) {
    g_mistakes += events().size() == subscribed_count() ? 0 : 1;
  }
#endif
  // Whatever happened, the next event reaches everyone who is left.
  for (listener& l : g_listeners) {
    l.acted = true;
  }
  send();
  return g_mistakes == 0;
}

}  // namespace

int main() {
  const int combinations = kActions * kActions * kActions * kActions;
  int first_bad = -1;
  for (int c = 0; c < combinations && first_bad < 0; ++c) {
    first_bad = holds(c) ? -1 : c;
  }
  CHECK_EQ(first_bad, -1);
  return metl_test::exit_code();
}
