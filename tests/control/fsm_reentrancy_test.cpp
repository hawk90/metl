// Regression test: fsm::dispatch must commit the new state BEFORE invoking the
// transition action. Previously the state was updated *after* the action, so an
// action that reentrantly called dispatch() still observed the old state and
// could re-fire the very transition in progress.

#include "assert_trip.hpp"
#include "metl_check.hpp"

#include <array>

#include <metl/fsm.hpp>

namespace {

enum class st { a, b, c };
enum class ev { go };

using fsm_t = metl::fsm<st, ev, 2>;

using hooked_fsm_t = metl::fsm<st, ev, 2, 3, 3>;

struct recorder {
  fsm_t* machine = nullptr;
  hooked_fsm_t* hooked = nullptr;
  int ab_count = 0;  // times the a->b transition action fired
  int bc_count = 0;  // times the b->c transition action fired
  bool reentered = false;

  void on_transition(st from, ev /*e*/, st to) {
    if (from == st::a && to == st::b) {
      ++ab_count;
      if (!reentered) {
        reentered = true;
        // Reentrant dispatch: with the fix, current_state_ is already 'b', so
        // this drives b->c instead of re-firing a->b.
        if (machine != nullptr) {
          (void)machine->dispatch(ev::go);
        } else {
          (void)hooked->dispatch(ev::go);
        }
      }
    } else if (from == st::b && to == st::c) {
      ++bc_count;
    }
  }
};

// Records hook calls as a string: "xA" for exit a, "eC" for enter c.
struct hook_log {
  char text[16] = {};
  int length = 0;

  void push(char kind, st state) {
    if (length + 2 < static_cast<int>(sizeof(text))) {
      text[length++] = kind;
      text[length++] = static_cast<char>('A' + static_cast<int>(state));
    }
  }
  void enter(st state) { push('e', state); }
  void exit(st state) { push('x', state); }

  bool equals(const char* expected) const {
    int i = 0;
    for (; expected[i] != '\0'; ++i) {
      if (i >= length || text[i] != expected[i]) {
        return false;
      }
    }
    return i == length;
  }
};

// An exit hook that dispatches again (#636). The state being left is still
// current there, so without the check the same transition fires again and the
// recursion never ends.
struct exit_dispatcher {
  metl::fsm<st, ev, 1, 0, 1>* machine = nullptr;
  int exits = 0;
  void on_exit(st /*state*/) {
    ++exits;
    if (exits < 4) {  // bounds the recursion if the check is missing
      (void)machine->dispatch(ev::go);
    }
  }
};

#if !METL_NO_EXCEPTIONS
// a -> b runs `outer`, which dispatches b -> c and catches what that
// transition's action throws.
struct throwing_chain {
  metl::fsm<st, ev, 3, 3, 3>* machine = nullptr;
  void outer(st, ev, st) {
    try {
      (void)machine->dispatch(ev::go);
    } catch (int) {
    }
  }
  void thrower(st, ev, st) { throw 1; }
};
#endif

// An action that dispatches once more, through a transition that ends in the
// state the outer transition is entering.
struct step_log {
  hook_log hooks;
  metl::fsm<st, ev, 2, 3, 3>* machine = nullptr;
  bool dispatch_on_enter = false;

  void enter(st state) {
    hooks.enter(state);
    if (dispatch_on_enter && state == st::b) {
      CHECK(machine->dispatch(ev::go));
    }
  }
  void exit(st state) { hooks.exit(state); }
  void act(st /*from*/, ev /*e*/, st to) { hooks.push('a', to); }
  void wrong(st /*from*/, ev /*e*/, st to) { hooks.push('?', to); }
};

struct redispatcher {
  metl::fsm<st, ev, 2, 3, 3>* machine = nullptr;
  bool fired = false;

  void on_transition(st /*from*/, ev /*e*/, st /*to*/) {
    if (!fired) {
      fired = true;
      (void)machine->dispatch(ev::go);
    }
  }
};

}  // namespace

int main() {
  recorder log;

  const std::array<metl::fsm_transition<st, ev>, 2> transitions{{
      {st::a, ev::go, st::b, metl::delegate<void(st, ev, st)>::bind<recorder, &recorder::on_transition>(log)},
      {st::b, ev::go, st::c, metl::delegate<void(st, ev, st)>::bind<recorder, &recorder::on_transition>(log)},
  }};

  fsm_t machine(st::a, transitions);
  log.machine = &machine;

  CHECK(machine.dispatch(ev::go));

  // With the fix: a->b fires exactly once, the reentrant dispatch drives b->c,
  // and the machine ends in state c. (The old, buggy behavior re-fired a->b:
  // ab_count == 2, bc_count == 0, and the machine stuck at b.)
  CHECK_EQ(log.ab_count, 1);
  CHECK_EQ(log.bc_count, 1);
  CHECK(machine.current_state() == st::c);

  // Hooks around a chained dispatch. `b` is passed
  // through inside a transition action, so it is neither entered nor exited:
  // the hooks run `exit a, enter c`. They used to run `exit a, exit b,
  // enter c, enter b` -- `b` exited before it was entered, and the last entry
  // hook naming a state the machine had already left.
  {
    hook_log hooks;
    recorder chain;
    using hooked_t = metl::fsm<st, ev, 2, 3, 3>;
    using hook_t = metl::fsm_state_hook<st>;
    using on_state = metl::delegate<void(st)>;

    const std::array<metl::fsm_transition<st, ev>, 2> table{{
        {st::a,
         ev::go,
         st::b,
         metl::delegate<void(st, ev, st)>::bind<recorder, &recorder::on_transition>(chain)},
        {st::b,
         ev::go,
         st::c,
         metl::delegate<void(st, ev, st)>::bind<recorder, &recorder::on_transition>(chain)},
    }};
    const std::array<hook_t, 3> entry{{
        {st::a, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::enter>(hooks)},
    }};
    const std::array<hook_t, 3> exit{{
        {st::a, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::exit>(hooks)},
    }};

    hooked_t hooked(st::a, table, entry, exit);
    chain.hooked = &hooked;
    CHECK(hooked.dispatch(ev::go));
    CHECK(hooked.current_state() == st::c);
    CHECK(hooks.equals("xAeC"));
  }

  // The nested dispatch ends in the state the outer transition is entering
  // (a -> b, whose action fires b -> b): b is entered once, by the nested
  // dispatch, and the outer transition does not enter it again (#770).
  {
    hook_log hooks;
    redispatcher again;
    using hooked_t = metl::fsm<st, ev, 2, 3, 3>;
    using hook_t = metl::fsm_state_hook<st>;
    using on_state = metl::delegate<void(st)>;
    using on_transition = metl::delegate<void(st, ev, st)>;

    const std::array<metl::fsm_transition<st, ev>, 2> table{{
        {st::a, ev::go, st::b, on_transition::bind<redispatcher, &redispatcher::on_transition>(again)},
        {st::b, ev::go, st::b, {}},
    }};
    const std::array<hook_t, 3> entry{{
        {st::a, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::enter>(hooks)},
    }};
    const std::array<hook_t, 3> exit{{
        {st::a, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::exit>(hooks)},
    }};

    hooked_t redispatch_machine(st::a, table, entry, exit);
    again.machine = &redispatch_machine;
    CHECK(redispatch_machine.dispatch(ev::go));
    CHECK(redispatch_machine.current_state() == st::b);
    CHECK(hooks.equals("xAeB"));
  }

  // Without a chained dispatch the order is unchanged: exit, action, entry.
  {
    hook_log hooks;
    using hooked_t = metl::fsm<st, ev, 1, 3, 3>;
    using hook_t = metl::fsm_state_hook<st>;
    using on_state = metl::delegate<void(st)>;

    const std::array<metl::fsm_transition<st, ev>, 1> table{{{st::a, ev::go, st::b, {}}}};
    const std::array<hook_t, 3> entry{{
        {st::a, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::enter>(hooks)},
    }};
    const std::array<hook_t, 3> exit{{
        {st::a, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::exit>(hooks)},
    }};

    hooked_t plain(st::a, table, entry, exit);
    CHECK(plain.dispatch(ev::go));
    CHECK(hooks.equals("xAeB"));
  }

  // A hook table with fewer hooks than slots: the unfilled slot is
  // {State{}, no handler}, and State{} is `a`. Entering `a` skips that slot and
  // runs the hook listed after it.
  {
    hook_log hooks;
    using hooked_t = metl::fsm<st, ev, 1, 2, 0>;
    using hook_t = metl::fsm_state_hook<st>;
    using on_state = metl::delegate<void(st)>;

    const std::array<metl::fsm_transition<st, ev>, 1> table{{{st::b, ev::go, st::a, {}}}};
    const std::array<hook_t, 2> entry{{
        {},
        {st::a, on_state::bind<hook_log, &hook_log::enter>(hooks)},
    }};
    hooked_t partial(st::b, table, entry, {});
    CHECK(partial.dispatch(ev::go));
    CHECK(hooks.equals("eA"));
  }

#if !METL_NO_EXCEPTIONS
  // An action that throws inside a chained dispatch, caught by the outer
  // action: the inner target is committed and never entered (fsm.hpp, dispatch),
  // so neither b nor c is entered, and leaving c later skips its exit hook.
  {
    hook_log hooks;
    throwing_chain chain;
    using hooked_t = metl::fsm<st, ev, 3, 3, 3>;
    using hook_t = metl::fsm_state_hook<st>;
    using on_state = metl::delegate<void(st)>;
    using action = metl::delegate<void(st, ev, st)>;

    const std::array<metl::fsm_transition<st, ev>, 3> table{{
        {st::a, ev::go, st::b, action::bind<throwing_chain, &throwing_chain::outer>(chain)},
        {st::b, ev::go, st::c, action::bind<throwing_chain, &throwing_chain::thrower>(chain)},
        {st::c, ev::go, st::a, {}},
    }};
    const std::array<hook_t, 3> entry{{
        {st::a, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::enter>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::enter>(hooks)},
    }};
    const std::array<hook_t, 3> exit{{
        {st::a, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::b, on_state::bind<hook_log, &hook_log::exit>(hooks)},
        {st::c, on_state::bind<hook_log, &hook_log::exit>(hooks)},
    }};

    hooked_t thrown(st::a, table, entry, exit);
    chain.machine = &thrown;
    CHECK(thrown.dispatch(ev::go));
    CHECK(thrown.current_state() == st::c);
    CHECK(hooks.equals("xA"));
    CHECK(thrown.dispatch(ev::go));
    CHECK(thrown.current_state() == st::a);
    CHECK(hooks.equals("xAeA"));
  }
#endif

  // dispatch from an exit hook is refused (#636). The machine is not used
  // after the trip: the longjmp leaves it mid-dispatch.
  if constexpr (metl_test::asserts_active) {
    exit_dispatcher looping;
    using looping_t = metl::fsm<st, ev, 1, 0, 1>;
    using on_state = metl::delegate<void(st)>;
    const std::array<metl::fsm_transition<st, ev>, 1> table{{{st::a, ev::go, st::b, {}}}};
    const std::array<metl::fsm_state_hook<st>, 1> exit{{
        {st::a, on_state::bind<exit_dispatcher, &exit_dispatcher::on_exit>(looping)},
    }};
    static looping_t looping_machine(st::a, table, {}, exit);
    looping.machine = &looping_machine;
    CHECK(metl_test::trips([] { (void)looping_machine.dispatch(ev::go); }));
    CHECK_EQ(looping.exits, 1);
  }

  // Hook order, with every step logged: exit, action, enter.
  {
    using rule = metl::fsm_transition<st, ev>;
    using action = metl::delegate<void(st, ev, st)>;
    using on_state = metl::delegate<void(st)>;
    step_log steps;
    const auto act = action::bind<step_log, &step_log::act>(steps);
    const auto enter = on_state::bind<step_log, &step_log::enter>(steps);
    const auto leave = on_state::bind<step_log, &step_log::exit>(steps);
    const std::array<metl::fsm_state_hook<st>, 3> entries{{{st::a, enter}, {st::b, enter}, {st::c, enter}}};
    const std::array<metl::fsm_state_hook<st>, 3> exits{{{st::a, leave}, {st::b, leave}, {st::c, leave}}};

    // A transition to the same state leaves it and enters it again. Of two
    // rules for one state and event, the first is used.
    const std::array<rule, 2> self_table{{
        {st::a, ev::go, st::a, act},
        {st::a, ev::go, st::c, action::bind<step_log, &step_log::wrong>(steps)},
    }};
    hooked_fsm_t self(st::a, self_table, entries, exits);
    CHECK(self.dispatch(ev::go));
    CHECK(self.current_state() == st::a);
    CHECK(steps.hooks.equals("xAaAeA"));

    // An entry hook that dispatches: its state was entered, so it is left.
    steps.hooks = hook_log{};
    steps.dispatch_on_enter = true;
    const std::array<rule, 2> chain_table{{{st::a, ev::go, st::b, act}, {st::b, ev::go, st::c, act}}};
    hooked_fsm_t chain(st::a, chain_table, entries, exits);
    steps.machine = &chain;
    CHECK(chain.dispatch(ev::go));
    CHECK(chain.current_state() == st::c);
    CHECK(steps.hooks.equals("xAaBeBxBaCeC"));
  }

  return metl_test::exit_code();
}
