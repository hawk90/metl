# METL Cookbook

Task-oriented recipes for common embedded / freestanding problems, using
METL's header-only, heap-free, exception-free building blocks.

Every recipe links a **compiled, CI-run example** under
[`examples/`](../examples) that builds clean under
`-Wall -Wextra -Werror -std=c++17` and passes its own self-checks; the snippets
here are short sketches of the same techniques. Build the examples with:

```sh
cmake -B build -S . -DMETL_BUILD_EXAMPLES=ON
cmake --build build -j
ctest --test-dir build -R metl_example --output-on-failure
```

CI builds the linked examples, not these snippets: they call functions the prose
introduces (`read_adc`, `toggle_led`).

## Contents

- [Non-standard contracts you must know](#non-standard-contracts-you-must-know)
- [A fixed-capacity vector without the heap](#a-fixed-capacity-vector-without-the-heap)
- [Key/value lookup with flat_map](#keyvalue-lookup-with-flat_map)
- [A bounded FIFO / rolling window with ring_buffer](#a-bounded-fifo--rolling-window-with-ring_buffer)
- [Error handling without exceptions](#error-handling-without-exceptions)
- [Per-tick scratch memory without malloc](#per-tick-scratch-memory-without-malloc)
- [An SPSC queue between an ISR and the main loop](#an-spsc-queue-between-an-isr-and-the-main-loop)
- [Memory-mapped register access](#memory-mapped-register-access)
- [A small finite state machine](#a-small-finite-state-machine)
- [A cooperative task (protothread)](#a-cooperative-task-protothread)
- [Running tasks by deadline instead of round-robin](#running-tasks-by-deadline-instead-of-round-robin)
- [A tick that does not wrap](#a-tick-that-does-not-wrap)
- [A zero-copy driver region (UART/SPI/DMA)](#a-zero-copy-driver-region-uartspidma)
- [Putting numbers in a string without stdio](#putting-numbers-in-a-string-without-stdio)
- [Reading numbers back off a wire](#reading-numbers-back-off-a-wire)

---

## Non-standard contracts you must know

METL deliberately diverges from the standard library in a few places. These are
the ones that bite people; read them before anything else.

| Behaviour | METL | `std::` equivalent |
| --- | --- | --- |
| `at(i)` out of range | **asserts** (aborts by default) | throws `std::out_of_range` |
| `optional::value()` when empty | **asserts** | throws `std::bad_optional_access` |
| `expected::value()` on error | **asserts** | throws `std::bad_expected_access` |
| `flat_map::operator[]` / `at()` | **do not exist**; `nth(i)` is the positional accessor | key lookup / insert (`std::map`) |
| A failed assert | is provably `[[noreturn]]` — **aborts**, never falls through | n/a |
| `function_ref` construction | **rejects rvalue callables** (deleted overload) | — (`std::function_ref`, P0792, accepts temporaries) |

Consequences:

- **There are no `metl::bad_*_access` exceptions.** METL never throws an
  exception of its own. With exceptions enabled it is exception-neutral: a throw
  from your element type, hasher or callback propagates, and the container stays
  valid. What it then holds:
  - **Adding one element at either end** of a sequence container leaves it
    unchanged, except that `push_overwrite` on a full ring may already have
    dropped the oldest element.
  - **Adding a new key** to a map or set leaves it unchanged if the element's
    constructor throws.
  - **Copy assignment** of any container leaves the elements copied so far.
  - **Shifting, assigning or adding several** elements in a sequence container
    (`insert`, `erase`, `assign`, `resize`, `swap`) can stop half-way: some
    elements are old, some new, some moved-from.
  - **A reorder that is interrupted** (a shift in `flat_map` / `flat_set`, a sift
    or `erase_if` in `fixed_priority_queue`, a `swap` of any of those or of an
    unordered container) leaves the container **empty** -- never half-sorted.

  Accessors with a precondition (`value()`, `operator*`, `at()`) assert when it is
  broken and, by default, `std::abort()`. **Always branch on
  `has_value()` / `operator bool` first**, or use the
  total accessors `value_or(default)` / `find()`.
- **The assert path cannot continue.** `metl::detail::assertion_failed` and
  `panic` are `[[noreturn]]` and call `std::abort()` after invoking the
  (customizable) handler, so even a user handler that mistakenly `return`s
  cannot fall through a failed precondition into undefined behaviour. On a
  microcontroller `abort()` usually hangs:
  [When a check fails](ASSERT_HANDLER.md) says what to do instead.
- **Checks are on in release builds by default.** `METL_HARDENING` keeps every
  `METL_ASSERT` unless you select `METL_HARDENING_NONE`; there the precondition
  asserts compile out and a broken precondition on an accessor (`operator[]`,
  `front()`, `value()`) is undefined behaviour, as with the `std` type it
  mirrors. Where the library itself would corrupt memory, hang, or hand back a
  hazard, a `METL_HARDEN` guard remains; the rule is in `config.hpp`.
- **`flat_map` is not `std::map`.** It has no `operator[]` or `at()`, so
  `m[k]` does not compile; `nth(i)` reaches the i-th entry in key order. To work
  by key, use `find(key)` (an iterator, `end()` when absent), `find_value(key)`
  (`mapped_type*` / `nullptr`), `contains(key)`, `try_emplace(key, value)`,
  `try_insert_or_assign(key, value)`, or `erase(key)`. The two `try_` forms
  return `std::pair<iterator, bool>`, as `std::map` does, with `end()` when a
  new key does not fit.
- **`function_ref` binds lvalues only.** Constructing one from a temporary
  callable is a compile error — **including passing a lambda directly as a
  `function_ref` parameter**, which `std::function_ref` allows — because the
  reference would dangle at the end of the full expression. Bind a named callable or a function pointer instead.

---

## A fixed-capacity vector without the heap

*Full example: [`examples/containers.cpp`](../examples/containers.cpp)*

```cpp
#include <metl/fixed_vector.hpp>

metl::fixed_vector<int, 8> v;  // capacity fixed at 8, storage is inline

v.push_back(10);               // asserts if it would overflow capacity
if (!v.try_push_back(20)) {    // returns false instead of asserting
    // handle "full"
}

for (int x : v) { /* ... */ }  // iterates like std::vector
v.pop_back();
int last = v.back();
```

### The `try_` rule, in one paragraph

Every operation that can fail because the container is full comes in two forms
(`spsc_queue` and `mpmc_queue` have only `try_X`).
`X(...)` treats "full" as a programming error: it asserts and aborts.
`try_X(...)` treats it as a normal outcome: it reports failure by return value
and leaves the container **exactly as it was** — never half-applied. Use `try_X`
wherever the size comes from runtime input (a parser, a protocol frame, a sensor
burst); use `X` where overflow would mean your capacity arithmetic is wrong and
you want to find out immediately.

Every `try_X` is `[[nodiscard]]`, so ignoring the answer is a compile warning
rather than a silent overflow. The pairs on `fixed_vector`:

```cpp
metl::fixed_vector<int, 8> v;

v.push_back(10);                       // asserts on overflow
v.resize(4);                           // asserts if 4 > capacity
v.assign(first, last);                 // asserts if the range does not fit
v.insert(v.begin(), 3, 0);             // asserts if 3 more do not fit

if (!v.try_push_back(20))    { /* full */ }
if (!v.try_resize(n))        { /* n came off the wire and is too big */ }
if (!v.try_assign(first, last)) { /* range too long; v is untouched */ }
if (!v.try_insert(v.begin(), 3, 0)) { /* refused; v is untouched */ }
```

`try_insert` returns `bool`, like every other sequence `try_` form; the header
says why. After a successful insert at `pos`, the new elements start at the index
`pos` had.

The full rule is [SCOPE.md §9](SCOPE.md#9-the-recoverable-api-contract).

## Key/value lookup with flat_map

*Full example: [`examples/containers.cpp`](../examples/containers.cpp)*

`flat_map` keeps entries sorted by key in inline storage and looks them up with
binary search. It has no `operator[]`: use `find` by key and `nth` by position
(see [contracts](#non-standard-contracts-you-must-know)).

```cpp
#include <metl/flat_map.hpp>

metl::flat_map<std::uint8_t, std::int32_t, 16> readings;

if (const auto [it, inserted] = readings.try_emplace(std::uint8_t{3}, 300); !inserted) {
    /* it == readings.end(): full. Otherwise it is the entry already there. */
}
if (readings.try_insert_or_assign(std::uint8_t{2}, 250).first == readings.end()) {
    /* full: a NEW key won't fit (an existing one is assigned) */
}

if (const std::int32_t* r = readings.find_value(2)) {   // KEY lookup -> pointer or null
    use(*r);
}
if (auto it = readings.find(2); it != readings.end()) {  // iterator, as std::map
    use(it->key, it->value);
}
if (readings.contains(5)) { /* ... */ }

for (const auto& kv : readings) {      // ascending key order
    use(kv.key, kv.value);
}

auto& first = readings.nth(0);         // POSITIONAL: lowest-key entry, NOT key 0
readings.erase(1);                     // erase BY key
```

## A bounded FIFO / rolling window with ring_buffer

*Full examples: [`examples/containers.cpp`](../examples/containers.cpp), and
[`examples/sensor_pipeline.cpp`](../examples/sensor_pipeline.cpp) for `as_spans()`*

```cpp
#include <metl/ring_buffer.hpp>

metl::ring_buffer<int, 4> rb;

if (!rb.try_push_back(1)) { /* full; nothing was clobbered */ }
rb.push_overwrite(2);       // drops the oldest element to make room when full

int oldest = rb.front();
int newest = rb.back();
rb.pop_front();             // consume oldest, queue-style
int nth = rb[0];            // indexed from the front

// The contents as contiguous memory: two pieces, because a ring wraps.
auto [older, newer] = rb.as_spans();
send(older.data(), older.size());
send(newer.data(), newer.size());  // empty when the ring has not wrapped
```

`push_overwrite` is the "keep the newest N samples" idiom for signal windows;
`try_push_back` is the strict bounded-FIFO idiom that refuses to overwrite.

## Error handling without exceptions

*Full example: [`examples/error_handling.cpp`](../examples/error_handling.cpp)*

```cpp
#include <metl/expected.hpp>
#include <metl/optional.hpp>
#include <variant>

enum class parse_error : std::uint8_t { empty, not_a_digit, overflow };

metl::expected<std::uint32_t, parse_error> parse_u32(const char* s) noexcept {
    if (!s || !*s) return metl::unexpected<parse_error>(parse_error::empty);
    // ...
    return value;   // implicit success
}

// Branch first; read value() only on the happy path (it ASSERTS on error).
if (auto r = parse_u32(text)) {
    use(r.value());
} else {
    switch (r.error()) { /* ... */ }
}

// optional: value_or() gives the default without an `if`.
std::int32_t gain = config_lookup("gain").value_or(1);

// std::variant: dispatch with visit (handles every alternative).
using result = std::variant<ok_result, busy_result>;
std::uint32_t code = std::visit([](auto&& alt) -> std::uint32_t {
    using A = std::decay_t<decltype(alt)>;
    if constexpr (std::is_same_v<A, busy_result>) return 1000u + alt.retry_ms;
    else return alt.value;
}, run_command(busy));
```

Remember: METL's `value()` and `operator*` **assert** — there is no
`bad_*_access` exception in METL. Check presence first, or use `value_or` /
`find`. `std::get` on the wrong alternative throws, or aborts under
`-fno-exceptions`, so check with `std::holds_alternative` or use `std::get_if`
([CHOOSING.md](CHOOSING.md#i-need-to-return-something-that-might-not-exist-or-might-fail)
shows how to route it to a handler).

## Per-tick scratch memory without malloc

*Full example: [`examples/allocators.cpp`](../examples/allocators.cpp)*

```cpp
#include <metl/monotonic_buffer.hpp>
#include <metl/arena_allocator.hpp>

// Bump allocator wiped as a whole each control-loop tick. No destructors run,
// so use it for trivially-destructible scratch only.
metl::monotonic_buffer<256> scratch;
for (;;) {
    auto* block = scratch.try_emplace<sample_block>();  // nullptr if it won't fit
    void* raw   = scratch.try_allocate(16, alignof(std::max_align_t));
    // ... use block / raw ...
    scratch.reset();   // O(1) reclaim of the whole tick
}

// Arena that records destructors and supports LIFO checkpoints.
metl::arena_allocator<512> arena;
auto* base = arena.try_emplace<connection>(1);
auto mark  = arena.mark();
auto* tmp  = arena.try_emplace<connection>(2);
arena.rewind(mark);   // destroys tmp (LIFO), keeps base
arena.reset();        // unwinds everything
```

## An SPSC queue between an ISR and the main loop

*Full example: [`examples/spsc_isr.cpp`](../examples/spsc_isr.cpp) (single-thread,
deterministic); [`examples/sensor_pipeline.cpp`](../examples/sensor_pipeline.cpp)
(two real threads)*

`spsc_queue` is wait-free with **exactly one** producer and **exactly one**
consumer. The canonical use is ISR (producer) to main loop (consumer):

```cpp
#include <metl/spsc_queue.hpp>

metl::spsc_queue<adc_sample, 8> q;   // capacity must be a power of two;
                                     // all 8 slots are usable

// ---- in the ISR ----
void adc_isr() {
    adc_sample s = read_adc();
    if (!q.try_push(s)) {
        ++g_overruns;   // full: DROP + count, never block in an ISR
    }
}

// ---- in the main loop ----
adc_sample s;
while (q.try_pop(s)) {
    process(s);
}
```

Rules: one producer role, one consumer role, power-of-two capacity, a
nothrow-movable `T`, and treat a
full queue as an expected drop condition rather than blocking.

## Memory-mapped register access

*Full example: [`examples/mmio_peripheral.cpp`](../examples/mmio_peripheral.cpp)*

```cpp
#include <metl/mmio.hpp>
#include <metl/bitfield.hpp>

// Name the fields instead of using magic numbers.
using cr_enable   = metl::bitfield_u32<0, 1>;
using cr_baud_div = metl::bitfield_u32<8, 16>;

// Compile-time fixed address:
using UART_CR = metl::mmio_register<std::uint32_t, 0x40013800>;
UART_CR::set_bits(cr_enable::mask);
UART_CR::modify(cr_baud_div::mask, cr_baud_div::insert(0u, divisor));

// Or a runtime address / pointer:
metl::mmio_ptr<std::uint32_t> cr{reinterpret_cast<volatile std::uint32_t*>(0x40013800)};
std::uint32_t v = cr.read();     // goes through read_once
cr.write(v | cr_enable::mask);

// Raw primitives, if you don't want a wrapper:
std::uint32_t x = metl::read_once(reg_ptr);
metl::write_once(reg_ptr, x);
metl::barrier_full();            // orders device accesses too: DMB SY on ARM, fence iorw,iorw on RISC-V
```

All accesses route through `read_once` / `write_once`, so the optimizer neither
drops nor merges them and keeps them in order **with each other**. It may still
move ordinary memory accesses across them. Before the write that starts a DMA
transfer, call `metl::barrier_release()`, or the buffer may not be filled yet;
after reading a "done" flag, call `metl::barrier_acquire()` before you read the
buffer.

## A small finite state machine

*Full example: [`examples/blinky_fsm.cpp`](../examples/blinky_fsm.cpp)*

```cpp
#include <metl/fsm.hpp>
#include <metl/delegate.hpp>

using transition = metl::fsm_transition<State, Event>;

const std::array<transition, N> transitions{{
    {State::off, Event::turn_on,  State::on,       {}},
    {State::on,  Event::tick,     State::on,       tick_action},  // self-loop w/ action
    {State::on,  Event::turn_off, State::off,      {}},
}};

metl::fsm<State, Event, transitions.size(), entry_hooks.size(), 0>
    machine(State::off, transitions, entry_hooks, {});

if (machine.dispatch(Event::turn_on)) {   // false if no matching transition
    // ... any exit hook, action and entry hook have run, in that order ...
}
State s = machine.current_state();
```

## A cooperative task (protothread)

*Full example: [`examples/coroutine_task.cpp`](../examples/coroutine_task.cpp)*

A `protothread` is a stackless task you poll from a super-loop. State that must
survive a yield lives in **class members** (never locals), and no two yield
points may share a source line.

```cpp
#include <metl/coro/protothread.hpp>

class blink_task : public metl::coro::protothread {
 public:
    bool run() noexcept {           // returns false=yielded, true=finished
        METL_PT_BEGIN();
        for (blinks_ = 0; blinks_ < 4; ++blinks_) {
            led_ = true;
            deadline_ = tick_ + 3;                 // member: survives the yield
            METL_PT_WAIT_UNTIL(tick_ >= deadline_);
            led_ = false;
            deadline_ = tick_ + 3;
            METL_PT_WAIT_UNTIL(tick_ >= deadline_);
        }
        METL_PT_END();
    }
    void set_tick(std::uint32_t t) noexcept { tick_ = t; }
 private:
    std::uint32_t tick_ = 0, deadline_ = 0;
    unsigned blinks_ = 0;
    bool led_ = false;
};

// super-loop:
blink_task t;
for (std::uint32_t tick = 0; !t.run(); ++tick) t.set_tick(tick);
```

For an explicit-state alternative without macros, see
[`metl/coro/stepper.hpp`](../include/metl/coro/stepper.hpp).

## Running tasks by deadline instead of round-robin

*Full example: [`examples/deadline_tasks.cpp`](../examples/deadline_tasks.cpp)*

`coro::scheduler` is round-robin: it polls every attached task on every pass, so
a task that only wants to run in 500 ms is still visited on every loop iteration
and has to check the clock itself. `coro::deadline_scheduler` keeps tasks in a
`fixed_priority_queue` ordered by deadline and polls only the ones that are due.

```cpp
#include <metl/coro/deadline_scheduler.hpp>

struct blink {
    std::uint32_t period;

    static metl::optional<std::uint32_t> poll(void* self, std::uint32_t now) noexcept {
        auto* task = static_cast<blink*>(self);
        toggle_led();
        return now + task->period;   // re-arm; return nullopt to retire
    }
};

metl::coro::deadline_scheduler<8> tasks;
blink led{500};

tasks.schedule(&led, &blink::poll, now_ms() + 500);   // asserts if full
// or: if (!tasks.try_schedule(...)) { /* full */ }

for (;;) {
    tasks.run_due(now_ms());
    if (const auto next = tasks.next_deadline()) {
        sleep_until(*next);       // nothing to do until then
    } else {
        wait_for_interrupt();
    }
}
```

How to write `sleep_until` without sleeping through an interrupt:
[Sleeping until there is work](#sleeping-until-there-is-work).

Three things worth knowing before you wire this to a timer:

- **The tick must not wrap.** `Tick` is compared with plain `<`. The tempting fix
  for a rolling hardware counter — comparing signed differences, `(int32_t)(a - b)
  < 0` — is *not* a strict weak ordering once the spread exceeds half a period,
  and a heap requires one, so the queue would misorder silently rather than fail.
  Widen the counter first with `metl::tick_extender` and pass its 64-bit tick
  (next section).
- **`run_due` is bounded by `max_dispatches`** (default 1024). A task that
  re-arms at a deadline already `<= now` is asking to run again inside the same
  call, which is legitimate for a catch-up timer but must not be unbounded.
- **A poll may schedule and cancel**, including itself. One slot is reserved for
  the running task's own re-arm while its poll is on the stack, so `try_schedule`
  reports full one slot early rather than letting the re-arm fail. Cancelling
  itself from inside its own poll does not stop it — its entry was already
  popped — so return `nullopt` to retire.

For the queue on its own — a work queue, a priority event list — use
`fixed_priority_queue` directly. It is a max-heap by default like
`std::priority_queue`; pass `std::greater<T>` for the min-heap that deadlines
want. `top()` is const-only on purpose: handing out a mutable reference would let
a caller change the key the heap is ordered by and silently break the invariant.

## A tick that does not wrap

*Full example: [`examples/tick_extender.cpp`](../examples/tick_extender.cpp)*

A 16-bit timer at 1 MHz wraps every 65 ms; a 32-bit cycle counter at 100 MHz
every 43 s. `tick_extender` widens it into a 64-bit tick that does not wrap
in any lifetime that matters:

```cpp
#include <metl/coro/deadline_scheduler.hpp>
#include <metl/tick_extender.hpp>

metl::tick_extender<16> ticks;   // irq_lock by default
metl::coro::deadline_scheduler<8, std::uint64_t> tasks;   // a 64-bit Tick to match
std::uint16_t read_timer() { return static_cast<std::uint16_t>(TIM3->CNT); }

extern "C" void TIM3_IRQHandler() {   // overflow interrupt
    clear_update_flag();
    (void)ticks.now(&read_timer);
}

for (;;) {
    tasks.run_due(ticks.now(&read_timer));
}
```

- **Pass the read, not the value.** `now()` calls it inside the lock; that is
  what keeps an ISR from updating the clock between the read and the update.
- **Call it more often than once per period.** The overflow interrupt alone is
  not quite enough, so call from the main loop too, or from a compare interrupt
  at half the period. The header says why.
- **A down-counter** (SysTick) is read as `mask - value`, and fits only when it
  wraps at the top: SysTick with `LOAD = 2^24 - 1`, not a short OS-tick reload.

## Sleeping until there is work

*Full example: [`examples/low_power_loop.cpp`](../examples/low_power_loop.cpp)*

A battery device runs what is due and then stops the core. The order of the steps
decides whether it ever sleeps through work:

```cpp
void sleep_until_work() {
    tick wait = longest_sleep;                    // nothing scheduled: still wake now and then
    if (const auto next = tasks.next_deadline()) {
        const tick at = ticks.now(&read_timer);
        if (*next <= at) { return; }              // due already: no timer for the past
        wait = *next - at < longest_sleep ? *next - at : longest_sleep;
    }
    start_wake_timer(wait);                       // the timer first
    if (events.empty()) {                         // the last look second
        metl::wait_for_event();                   // the sleep third
    }
}
```

- **An interrupt between the last look and the sleep is not lost.** Returning from it
  sets the core's event register, and `WFE` returns at once when that is set. The price
  is one extra pass of the loop after each wake-up.
- **`WFI` has no such memory.** To use it, hold `metl::irq_lock` from the last look until
  after the `WFI`: a masked interrupt still ends the sleep, and its handler runs
  when the lock is released. Do not do this with `wait_for_event()`: a masked interrupt
  does not end a `WFE`.
- **`longest_sleep` is at most half the period of the counter** under `tick_extender`, and
  at most what the wake-up timer can count. A distant deadline is reached in parts.
- **Deep sleep can stop the counter.** Measure the time slept with a clock that keeps
  running and add it, or take the deadlines from that clock.

## A zero-copy driver region (UART/SPI/DMA)

*Full example: [`examples/uart_byte_ring.cpp`](../examples/uart_byte_ring.cpp)*

A driver does not want to push bytes one at a time. It wants a **region** — an
address and a length to hand the peripheral, then one "I moved n bytes" call.
`ring_buffer` cannot give you that: `as_spans()` shows the elements it already
holds, not its free space, and it is not safe between two contexts.
`spsc_byte_ring` exists for exactly this.

```cpp
#include <metl/spsc_byte_ring.hpp>

metl::spsc_byte_ring<256> rx;

// Producer (driver / ISR):
auto region = rx.writable_span();
if (!region.empty()) {
    const std::size_t got = uart_receive(region.data(), region.size());
    rx.commit_write(got);              // publish exactly what was moved
}

// Consumer (main loop): parse in place, no copy
auto in = rx.readable_span();
const std::size_t used = parse(in);
rx.consume(used);
```

**The seam is visible, and that is the design.** Both spans stop at the physical
end of the buffer, so `writable_span().size()` can be smaller than
`writable_size()` — that is the wrap, not a full ring. Ask again after
committing/consuming to reach the rest. What *is* guaranteed: **an empty span
means full (or empty) and nothing else**, so `if (region.empty())` is a correct
"no room" test.

Before you point DMA at it: **METL does no cache maintenance.** If your DMA
engine is not coherent with the data cache, invalidate the region before reading
what DMA deposited and clean it before DMA transmits what you wrote. The
operations are core- and MPU-specific; METL has no portable way to do them.
Maintenance works by cache line, so give the ring the line size as its second
argument, `spsc_byte_ring<512, 32>` on a Cortex-M7: then no line the storage
covers also holds the ring's indices. While a transfer fills the region, do not
call `commit_write` until it reports its count.

If you are copying anyway and there is only one thread, `ring_buffer` is simpler
and does not make you think about any of this.

## Putting numbers in a string without stdio

*Full example: [`examples/log_line.cpp`](../examples/log_line.cpp)*

`fixed_string` holds text but has no way to put a **number** into it. The usual
fallbacks are `snprintf` — which pulls stdio into the image, allocates on some
libcs, and returns what *would* have been written rather than what was — or a
hand-rolled digit loop in every project.

```cpp
#include <metl/fixed_string.hpp>
#include <metl/format.hpp>

char scratch[24];                       // 24 holds any 64-bit value, sign included
metl::fixed_string<64> line;

line.append("temp=");
line.append(metl::span<const char>(metl::format_int(scratch, -215)));
line.append(" status=0x");
line.append(metl::span<const char>(metl::format_hex(scratch, 0x2au, 4, metl::hex_case::upper)));
// -> "temp=-215 status=0x002A"
```

Six functions, in `try_`/asserting pairs like everything else:
`format_uint`, `format_int`, `format_hex` and their `try_` forms. The `try_` forms
return an **empty span** when the buffer is too small — unambiguous, because a
number is always at least one character — and leave the buffer untouched.

Two things that are decisions rather than omissions:

- **The result is not NUL-terminated.** It is a span, and its size is the length.
  Feed it to `fixed_string::try_append(span<const char>)` or write it straight out.
- **A too-narrow fixed hex width is refused, not truncated.**
  `try_format_hex(out, 0xabcdu, 2)` returns empty (and `format_hex` asserts)
  rather than producing `"cd"`: a register dump missing its high nibbles is
  worse than no dump.

Passing a signed value to `format_uint` (or `format_hex`) is a compile error with a
message saying why, rather than a huge number at runtime.

## Reading numbers back off a wire

*Full example: [`examples/wire_values.cpp`](../examples/wire_values.cpp)*

The mirror of the section above. Bytes arrive, and the fields inside them have to
become integers **of a declared width, without trusting the sender**. The usual
fallback is `strtol`: locale-aware, reports failure through `errno`, and takes a
NUL-terminated string — which is exactly what a UART does not send.

```cpp
#include <metl/parse.hpp>

const metl::span<const char> field = /* bytes from the wire, no NUL */;

if (const auto seq = metl::try_parse_uint<std::uint16_t>(field)) {
    use(seq->value);          // the number
    rest = seq->tail;         // and where the next field starts
} else switch (seq.error()) {
    case metl::parse_error::empty:        /* nothing arrived yet */        break;
    case metl::parse_error::not_a_number: /* the sender is broken */       break;
    case metl::parse_error::out_of_range: /* needs a wider field */        break;
}
```

Six functions in `try_`/asserting pairs, mirroring `format.hpp` exactly:
`parse_uint`, `parse_int`, `parse_hex` and their `try_` forms. Each `try_` form
also takes a second span, set to what follows the number even when it is
`out_of_range`, so one oversized field does not end a list:
`try_parse_uint<std::uint16_t>(line, line)`.

Two things that are decisions rather than omissions:

- **Overflow is reported, never wrapped.** `try_parse_uint<std::uint8_t>` on
  `"256"` is `out_of_range`, not `0`. A parser that wraps turns a corrupt packet
  into a plausible reading.
- **No `0x` prefix**, because `format_hex` writes none. Strip it yourself with
  `text.subspan(2)` if your wire format has one.

The asserting forms (`parse_uint` and friends) are for text **you** produced or
control — a compile-time table, or something `format_uint` just wrote. Text off a
wire is untrusted by definition, and turning a malformed packet into a reset is
not error handling.
