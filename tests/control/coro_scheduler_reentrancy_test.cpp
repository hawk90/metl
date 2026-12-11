// Regression test: scheduler::run_once must stay memory-safe when a task
// detaches (or attaches) other tasks — or itself — from within its own poll().
//
// The previous implementation cached the vector size/index and compacted in
// place, so a detach() during poll() shifted elements and left run_once reading
// stale / out-of-bounds slots. Run under ASan/UBSan this test would trip on the
// old code.
//
// The contract cases live in scheduler_contract.hpp, shared with the intrusive
// variant (#337); the case here is the array's alone.

#include "control/scheduler_contract.hpp"
#include "metl_check.hpp"

#include <cstddef>

#include <metl/coro/scheduler.hpp>

namespace {

// ---- Array only: nested rounds hold every attachment number ----
// Three rounds nested inside polls, each holding one attachment number, use
// all 2 * Capacity + 1 of them at Capacity 1. Each level detaches itself,
// attaches the next level and runs a round, which polls it; the innermost,
// with no task attached, then tries one more attach. The intrusive variant
// numbers nothing, so it has no such limit.
using tiny_sched_t = metl::coro::scheduler<1>;

struct level {
  tiny_sched_t* sched = nullptr;
  level* next = nullptr;
  void* probe = nullptr;
  bool probe_attached = true;  // what the innermost try_attach returned
};

bool poll_forever_tiny(void*) noexcept {
  return true;
}

bool descend(void* p) noexcept {
  auto* l = static_cast<level*>(p);
  (void)l->sched->detach(*l);
  if (l->next != nullptr) {
    CHECK(l->sched->try_attach(l->next, &descend));
    (void)l->sched->run_once();
  } else {
    CHECK_EQ(l->sched->size(), std::size_t{0});
    l->probe_attached = l->sched->try_attach(l->probe, &poll_forever_tiny);
  }
  return false;
}

// ---- Array only: a nested round leaves out the tasks still being polled ----
// A poll that runs a round of its own scheduler (#743). That round must not
// enter a task whose poll has not returned -- the caller itself, or a task an
// outer round is in the poll of -- and polls the others as usual.
using nest_sched_t = metl::coro::scheduler<4>;

struct nester {
  nest_sched_t* sched = nullptr;
  int polls = 0;
  int depth = 0;
  int max_depth = 0;
  bool nest_on_first = false;   // run a round from the first poll
  bool reattach_first = false;  // detach and attach itself before that round
  std::size_t inner_result = 99;
};

bool nest_poll(void* p) noexcept {
  auto* n = static_cast<nester*>(p);
  ++n->polls;
  if (++n->depth > n->max_depth) {
    n->max_depth = n->depth;
  }
  if (n->nest_on_first && n->polls == 1) {
    if (n->reattach_first) {
      CHECK(n->sched->detach_raw(n));
      CHECK(n->sched->try_attach(n, &nest_poll));
    }
    n->inner_result = n->sched->run_once();
  }
  --n->depth;
  return true;
}

void nested_round_skips_running_tasks() {
  // The task that runs the round is left out of it; another task is polled.
  {
    nest_sched_t sched;
    nester a;
    nester b;
    a.sched = &sched;
    b.sched = &sched;
    a.nest_on_first = true;
    CHECK(sched.try_attach(&a, &nest_poll));
    CHECK(sched.try_attach(&b, &nest_poll));
    CHECK_EQ(sched.run_once(), std::size_t{2});
    CHECK_EQ(a.polls, 1);
    CHECK_EQ(a.max_depth, 1);
    CHECK_EQ(a.inner_result, std::size_t{1});  // b only
    CHECK_EQ(b.polls, 2);                      // the nested round, then the outer one
  }
  // The same when it detached and attached itself first: a new attachment,
  // the same task, still running.
  {
    nest_sched_t sched;
    nester a;
    a.sched = &sched;
    a.nest_on_first = true;
    a.reattach_first = true;
    CHECK(sched.try_attach(&a, &nest_poll));
    (void)sched.run_once();
    CHECK_EQ(a.polls, 1);
    CHECK_EQ(a.max_depth, 1);
    CHECK_EQ(a.inner_result, std::size_t{0});
    CHECK(sched.is_attached_raw(&a));
  }
  // Two levels: a runs a round, in which b runs one; the innermost round
  // leaves out both and polls c.
  {
    nest_sched_t sched;
    nester a;
    nester b;
    nester c;
    a.sched = &sched;
    b.sched = &sched;
    c.sched = &sched;
    a.nest_on_first = true;
    b.nest_on_first = true;
    CHECK(sched.try_attach(&a, &nest_poll));
    CHECK(sched.try_attach(&b, &nest_poll));
    CHECK(sched.try_attach(&c, &nest_poll));
    (void)sched.run_once();
    CHECK_EQ(a.polls, 1);
    CHECK_EQ(a.max_depth, 1);
    CHECK_EQ(b.max_depth, 1);
    CHECK_EQ(b.inner_result, std::size_t{1});  // c only: a and b are running
    CHECK_EQ(a.inner_result, std::size_t{2});  // b and c
  }
}

}  // namespace

int main() {
  metl_test::scheduler_contract::reentrancy_contract<metl_test::array_policy>();
  nested_round_skips_running_tasks();

  // try_attach reports false although no task is attached, as its contract
  // says; once the rounds unwind, the numbers are free again.
  {
    tiny_sched_t sched;
    int probe = 0;
    level innermost{&sched, nullptr, &probe};
    level middle{&sched, &innermost, nullptr};
    level outer{&sched, &middle, nullptr};
    CHECK(sched.try_attach(&outer, &descend));
    (void)sched.run_once();
    CHECK(!innermost.probe_attached);
    CHECK_EQ(sched.size(), std::size_t{0});
    CHECK(sched.try_attach(&probe, &poll_forever_tiny));
  }

  return metl_test::exit_code();
}
