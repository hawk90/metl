#pragma once
// The element the throw-and-destructor sweeps put into METL's types: any step
// of its life can throw, and its end can call back into whatever holds it.
// Used by *_sweep_test.cpp, which need exceptions.

#include <cstddef>

namespace sweep {

inline constexpr int kMovedFrom = -1;
inline int g_countdown = -1;          // throws when it reaches 0; negative = never
inline bool g_keep_throwing = false;  // every later step throws too, so undoing a step fails
inline void (*g_on_end)(int id) = nullptr;

// Every live element holds a ticket. A plain count would hide a leak and a
// double destroy that cancel out. Tickets rather than addresses, which CodeQL
// reports as escaping (cpp/stack-address-escape).
inline constexpr std::size_t kTickets = 128;
inline bool g_taken[kTickets] = {};
inline int g_mistakes = 0;
inline std::size_t take_ticket() {
  for (std::size_t ticket = 0; ticket < kTickets; ++ticket) {
    if (!g_taken[ticket]) {
      g_taken[ticket] = true;
      return ticket;
    }
  }
  ++g_mistakes;
  return 0;
}
inline void give_back(std::size_t ticket) {
  g_mistakes += g_taken[ticket] ? 0 : 1;  // destroyed twice
  g_taken[ticket] = false;
}
inline std::size_t alive() {
  std::size_t count = 0;
  for (const bool taken : g_taken) {
    count += taken ? 1 : 0;
  }
  return count;
}
inline void retire_the_rest() {
  for (bool& taken : g_taken) {
    g_mistakes += taken ? 1 : 0;  // leaked
    taken = false;
  }
}
// After a stop that left the objects half switched: nothing may destroy them.
inline void abandon_the_rest() {
  for (bool& taken : g_taken) {
    taken = false;
  }
}

// Copying, moving or assigning reads or writes an element that must still be alive.
inline void must_live(std::size_t ticket) {
  g_mistakes += g_taken[ticket] ? 0 : 1;
}

inline void tick() {
  if (g_countdown > 0) {
    --g_countdown;
  } else if (g_countdown == 0) {
    g_countdown = g_keep_throwing ? 0 : -1;
    throw 42;
  }
}

// `MoveThrows` false lets the unordered tables rebuild in place, and flat_map
// and flat_set relocate without a handler: other code than the true form runs.
template <bool MoveThrows>
struct element {
  int id;
  std::size_t ticket = 0;

  explicit element(int i) noexcept : id(i), ticket(take_ticket()) {}
  element(const element& other) : id(other.id) {
    must_live(other.ticket);
    tick();
    ticket = take_ticket();
  }
  element(element&& other) noexcept(!MoveThrows) : id(other.id) {
    must_live(other.ticket);
    if constexpr (MoveThrows) {
      tick();
    }
    other.id = kMovedFrom;
    ticket = take_ticket();
  }
  element& operator=(const element& other) {
    must_live(ticket);
    must_live(other.ticket);
    tick();
    id = other.id;
    return *this;
  }
  element& operator=(element&& other) noexcept(!MoveThrows) {
    must_live(ticket);
    must_live(other.ticket);
    if constexpr (MoveThrows) {
      tick();
    }
    const int taken = other.id;
    other.id = kMovedFrom;
    id = taken;
    return *this;
  }
  // The shell a relocation leaves behind is not an element any more, so only
  // the end of a real one calls back.
  ~element() {
    give_back(ticket);
    if (id != kMovedFrom && g_on_end != nullptr) {
      g_on_end(id);
    }
  }
};

// Has no move of its own, so a relocation copies it and then ends the original:
// a real element, whose destructor calls back, where the others leave a shell.
struct copied_element {
  int id;
  std::size_t ticket = 0;

  explicit copied_element(int i) noexcept : id(i), ticket(take_ticket()) {}
  copied_element(const copied_element& other) : id(other.id) {
    must_live(other.ticket);
    tick();
    ticket = take_ticket();
  }
  copied_element& operator=(const copied_element& other) {
    must_live(ticket);
    must_live(other.ticket);
    tick();
    id = other.id;
    return *this;
  }
  ~copied_element() {
    give_back(ticket);
    if (g_on_end != nullptr) {
      g_on_end(id);
    }
  }
};

}  // namespace sweep
