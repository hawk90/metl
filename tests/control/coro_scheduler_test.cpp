// metl::coro::scheduler: attaching protothreads and steppers, detach,
// run_until_idle's bound and hand-offs (the contract, shared with the
// intrusive variant in scheduler_contract.hpp), and capacity exhaustion.

#include "control/scheduler_contract.hpp"
#include "metl_check.hpp"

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
  metl_test::scheduler_contract::basic_contract<array_policy>();

  // ---- Capacity exhaustion: try_attach returns false when full. --------
  {
    n_yield_thread<array_policy> x;
    x.target = 1;
    n_yield_thread<array_policy> y;
    y.target = 1;
    n_yield_thread<array_policy> z;
    z.target = 1;
    metl::coro::scheduler<2> sched;
    CHECK_EQ(sched.capacity(), 2u);

    CHECK(sched.try_attach_protothread(x));
    CHECK(sched.try_attach_protothread(y));
    // Full now.
    CHECK(!sched.try_attach_protothread(z));
    CHECK_EQ(sched.size(), 2u);

    // Drain so a slot opens.
    const auto rounds = sched.run_until_idle();
    (void)rounds;
    CHECK(sched.empty());

    // Attach z now succeeds.
    CHECK(sched.try_attach_protothread(z));
    sched.run_until_idle();
    CHECK(sched.empty());
    CHECK_EQ(z.hits, 1);
  }

  // ---- Typed detach finds a stepper that is not the first base. --------
  {
    metl::coro::scheduler<2> sched;
    second_base_stepper task;
    sched.attach_stepper(task);
    CHECK(sched.is_attached(task));
    CHECK(sched.detach(task));
    CHECK(sched.empty());
    CHECK(!sched.is_attached(task));
  }

  // ---- ...and a protothread, by itself or by any base reference. -------
  {
    metl::coro::scheduler<2> sched;
    second_base_protothread task;
    const metl::coro::protothread& as_protothread = task;
    const first_base& as_first = task;
    sched.attach_protothread(task);
    CHECK(sched.is_attached(task));
    CHECK(sched.is_attached(as_protothread));
    // The stored subobject address still reaches the task's own run().
    CHECK_EQ(sched.run_once(), 1u);
    CHECK_EQ(task.runs, 1);
    // A base that is not the protothread names another address.
    CHECK(!sched.is_attached(as_first));
    metl::coro::protothread& base = task;
    CHECK(sched.detach(base));
    CHECK(sched.empty());
    CHECK(!sched.is_attached(task));
  }

  return metl_test::exit_code();
}
