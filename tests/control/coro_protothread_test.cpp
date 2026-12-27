#include "metl_check.hpp"

#include <metl/coro/protothread.hpp>

namespace {

// A protothread that yields five times, incrementing a counter each turn.
class counter_thread : public metl::coro::protothread {
 public:
  int counter = 0;

  bool run() noexcept {
    METL_PT_BEGIN();
    while (counter < 5) {
      ++counter;
      METL_PT_YIELD();
    }
    METL_PT_END();
  }
};

// Protothread that waits on an external boolean, then waits while another is
// true, then completes.
class gated_thread : public metl::coro::protothread {
 public:
  bool gate_open = false;
  bool busy = true;
  int phase = 0;

  bool run() noexcept {
    METL_PT_BEGIN();
    METL_PT_WAIT_UNTIL(gate_open);
    phase = 1;
    METL_PT_WAIT_WHILE(busy);
    phase = 2;
    METL_PT_END();
  }
};

// Protothread that loops indefinitely until an explicit exit flag is set.
class restartable_thread : public metl::coro::protothread {
 public:
  int loops = 0;
  bool should_exit = false;

  bool run() noexcept {
    METL_PT_BEGIN();
    while (true) {
      ++loops;
      if (should_exit) {
        METL_PT_EXIT();
      }
      METL_PT_YIELD();
    }
    METL_PT_END();
  }
};

// The usual task of a firmware. Not `while (true)`: MSVC calls only the code after a
// `for (;;)` unreachable (#923), so this must build without a warning.
class endless_thread : public metl::coro::protothread {
 public:
  int turns = 0;

  bool run() noexcept {
    METL_PT_BEGIN();
    for (;;) {
      ++turns;
      METL_PT_YIELD();
    }
    METL_PT_END();
  }
};

// Protothread that restarts itself twice before running past the restart.
class self_restarting_thread : public metl::coro::protothread {
 public:
  int starts = 0;
  int past_restart = 0;

  bool run() noexcept {
    METL_PT_BEGIN();
    ++starts;
    if (starts < 3) {
      METL_PT_RESTART();
    }
    ++past_restart;
    METL_PT_END();
  }
};

}  // namespace

int main() {
  // ---- counter_thread: yield 5 times then exit. ------------------------
  {
    counter_thread t;
    CHECK(!t.is_done());

    // First five polls should yield, counter advancing 1..5.
    for (int i = 1; i <= 5; ++i) {
      CHECK(!t.run());
      CHECK_EQ(t.counter, i);
      CHECK(!t.is_done());
    }

    // Sixth poll exits the while-loop and completes.
    CHECK(t.run());
    CHECK(t.is_done());
    CHECK_EQ(t.counter, 5);

    // A finished task stays done, also when it is run again.
    CHECK(t.run());
    CHECK(t.is_done());
    CHECK_EQ(t.counter, 5);

    // Reset clears the done flag and restarts from the beginning.
    t.counter = 0;
    t.reset();
    CHECK(!t.is_done());
    CHECK(!t.run());
    CHECK_EQ(t.counter, 1);
  }

  // ---- gated_thread: METL_PT_WAIT_UNTIL / METL_PT_WAIT_WHILE -----------
  {
    gated_thread g;
    // Gate closed, busy true: should stay at phase 0.
    CHECK(!g.run());
    CHECK_EQ(g.phase, 0);
    CHECK(!g.run());
    CHECK_EQ(g.phase, 0);

    // Open the gate. Next poll proceeds past WAIT_UNTIL, reaches WAIT_WHILE.
    g.gate_open = true;
    CHECK(!g.run());
    CHECK_EQ(g.phase, 1);

    // Still busy: stays at phase 1.
    CHECK(!g.run());
    CHECK_EQ(g.phase, 1);

    // Clear busy: next poll runs to completion.
    g.busy = false;
    CHECK(g.run());
    CHECK(g.is_done());
    CHECK_EQ(g.phase, 2);
  }

  // ---- restartable_thread: reset() / METL_PT_EXIT ----------------------
  {
    restartable_thread r;
    // loops -> 1, yield
    CHECK(!r.run());
    CHECK_EQ(r.loops, 1);
    // loops -> 2, yield
    CHECK(!r.run());
    CHECK_EQ(r.loops, 2);

    // External reset() rewinds.
    r.reset();
    CHECK(!r.is_done());
    // loops -> 3 (loops field not cleared), yield
    CHECK(!r.run());
    CHECK_EQ(r.loops, 3);

    // Now ask for exit.
    r.should_exit = true;
    CHECK(r.run());
    CHECK(r.is_done());
    CHECK_EQ(r.loops, 4);
  }

  // ---- endless_thread: never done ---------------------------------------
  {
    endless_thread e;
    for (int i = 1; i <= 3; ++i) {
      CHECK(!e.run());
      CHECK(!e.is_done());
      CHECK_EQ(e.turns, i);
    }
  }

  // ---- self_restarting_thread: METL_PT_RESTART --------------------------
  // Each restart ends the run without reaching the code after it, and the next
  // run starts from the top.
  {
    self_restarting_thread s;
    for (int i = 1; i <= 2; ++i) {
      CHECK(!s.run());
      CHECK(!s.is_done());
      CHECK_EQ(s.starts, i);
      CHECK_EQ(s.past_restart, 0);
    }
    CHECK(s.run());
    CHECK(s.is_done());
    CHECK_EQ(s.starts, 3);
    CHECK_EQ(s.past_restart, 1);
  }

  return metl_test::exit_code();
}
