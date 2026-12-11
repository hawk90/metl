// metl::coro::scheduler: attaching protothreads and steppers, detach,
// run_until_idle's bound and hand-offs (the contract, shared with the
// intrusive variant in scheduler_contract.hpp), and capacity exhaustion.

#include "control/scheduler_contract.hpp"

#include <metl/coro/scheduler.hpp>

namespace {

using metl_test::array_policy;
using metl_test::scheduler_contract::n_yield_thread;

// Tasks whose stepper or protothread base is not their first subobject
// (#164): a lookup by the object's own address missed the stored subobject,
// detach returned false and the task stayed attached.
struct first_base {
  int word = 1;
  virtual ~first_base() = default;
};
struct second_base_stepper : first_base, metl::coro::stepper {
  metl::coro::step_result step() noexcept override { return metl::coro::step_result::yield; }
};
struct second_base_protothread : first_base, metl::coro::protothread {
  int runs = 0;
  bool run() noexcept {
    ++runs;
    return false;
  }
};

}  // namespace

int main() {
  if (const int failed = metl_test::scheduler_contract::basic_contract<array_policy>()) {
    return failed;
  }

  // ---- Capacity exhaustion: try_attach returns false when full. --------
  {
    n_yield_thread<array_policy> x;
    x.target = 1;
    n_yield_thread<array_policy> y;
    y.target = 1;
    n_yield_thread<array_policy> z;
    z.target = 1;
    metl::coro::scheduler<2> sched;
    if (sched.capacity() != 2) {
      return 48;
    }

    if (!sched.try_attach_protothread(x)) {
      return 40;
    }
    if (!sched.try_attach_protothread(y)) {
      return 41;
    }
    // Full now.
    if (sched.try_attach_protothread(z)) {
      return 42;
    }
    if (sched.size() != 2) {
      return 43;
    }

    // Drain so a slot opens.
    const auto rounds = sched.run_until_idle();
    (void)rounds;
    if (!sched.empty()) {
      return 44;
    }

    // Attach z now succeeds.
    if (!sched.try_attach_protothread(z)) {
      return 45;
    }
    sched.run_until_idle();
    if (!sched.empty()) {
      return 46;
    }
    if (z.hits != 1) {
      return 47;
    }
  }

  // ---- Typed detach finds a stepper that is not the first base. --------
  {
    metl::coro::scheduler<2> sched;
    second_base_stepper task;
    sched.attach_stepper(task);
    if (!sched.is_attached(task)) {
      return 60;
    }
    if (!sched.detach(task) || !sched.empty() || sched.is_attached(task)) {
      return 61;
    }
  }

  // ---- ...and a protothread, by itself or by any base reference. -------
  {
    metl::coro::scheduler<2> sched;
    second_base_protothread task;
    const metl::coro::protothread& as_protothread = task;
    const first_base& as_first = task;
    sched.attach_protothread(task);
    if (!sched.is_attached(task) || !sched.is_attached(as_protothread)) {
      return 62;
    }
    // The stored subobject address still reaches the task's own run().
    if (sched.run_once() != 1 || task.runs != 1) {
      return 63;
    }
    // A base that is not the protothread names another address.
    if (sched.is_attached(as_first)) {
      return 64;
    }
    metl::coro::protothread& base = task;
    if (!sched.detach(base) || !sched.empty() || sched.is_attached(task)) {
      return 65;
    }
  }

  return 0;
}
