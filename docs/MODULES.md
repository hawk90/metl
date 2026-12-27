# Modules

> **New here?** [**docs/CHOOSING.md**](CHOOSING.md) is organised by what you
> are trying to do — "I need a FIFO", "I need to move bytes from an ISR" — and says
> when *not* to use each type. The list below is the reference; that page is the
> way in. It also has the table of
> [what each operation invalidates](CHOOSING.md#what-an-operation-invalidates)
> -- which differs from `std` for the flat containers and the rings.

## Core types

- [`span`](../include/metl/span.hpp) — non-owning contiguous view.
- [`optional`](../include/metl/optional.hpp) — value-or-empty with monadic ops.
- [`expected`](../include/metl/expected.hpp) — value-or-error, including `void`.
- One of several alternatives: use `std::variant`;
  [CHOOSING.md](CHOOSING.md#i-need-to-return-something-that-might-not-exist-or-might-fail)
  shows how to check before `std::get` without exceptions.
- [`in_place`](../include/metl/in_place.hpp) — in-place construction tags.
- [`type_traits`](../include/metl/type_traits.hpp) — `storage_for<T>` and
  `remove_cvref_t<T>`.
- [`hash`](../include/metl/hash.hpp) — FNV-1a hashing and `hash_combine`.

Error handling without exceptions — worked example:
[`examples/error_handling.cpp`](../examples/error_handling.cpp)
(`expected` + `optional` + `std::variant`).

> Contract note: `optional::value()` and `expected::value()` **assert** (abort)
> on the empty / error case — there is no `bad_*_access` exception. Check
> `has_value()` first, or use `value_or` / `find`.

## Containers

- [`fixed_vector`](../include/metl/fixed_vector.hpp),
  [`fixed_string`](../include/metl/fixed_string.hpp).
- [`format`](../include/metl/format.hpp) — bounded integer-to-text (decimal, signed,
  hex with optional zero padding) for logs and protocol fields. No `<cstdio>`, no
  format-string parser, and the scratch buffer is the caller's.
- [`parse`](../include/metl/parse.hpp) — the mirror: bounded text-to-integer for
  fields arriving off a wire. Takes a `span`, never a `const char*`, and reports
  an out-of-range value instead of wrapping it. No `<charconv>`, no `strtol`.
- [`fixed_queue`](../include/metl/fixed_queue.hpp),
  [`fixed_stack`](../include/metl/fixed_stack.hpp),
  [`fixed_deque`](../include/metl/fixed_deque.hpp).
- [`ring_buffer`](../include/metl/ring_buffer.hpp).
- [`fixed_priority_queue`](../include/metl/fixed_priority_queue.hpp) — bounded binary
  heap; max-heap by default, `std::greater<T>` for the min-heap deadlines want.
- [`flat_map`](../include/metl/flat_map.hpp),
  [`flat_set`](../include/metl/flat_set.hpp).
- [`static_unordered_map`](../include/metl/static_unordered_map.hpp),
  [`static_unordered_set`](../include/metl/static_unordered_set.hpp).
- [`intrusive_list`](../include/metl/intrusive_list.hpp),
  [`intrusive_forward_list`](../include/metl/intrusive_forward_list.hpp) — link
  objects the caller owns, with no capacity and no storage. The hook records its
  list, so destroying a linked element, linking it twice or erasing it through
  another list stops the program at every hardening level.

Worked example: [`examples/containers.cpp`](../examples/containers.cpp)
(`fixed_vector` + `flat_map` + `ring_buffer`).

**Every operation that can run out of capacity comes in two forms.** `X(...)`
treats "full" as a programming error and asserts; `try_X(...)` treats it as a
normal outcome, reports it by return value, and leaves the container **exactly as
it was** — never half-applied. The one known exception,
`mpmc_queue::try_emplace` with a constructor that can throw, is described in
[SCOPE.md §9](SCOPE.md#r1--the-pair).

```cpp
v.push_back(x);                          // asserts on overflow
if (!v.try_push_back(x)) { /* full */ }  // [[nodiscard]] — ignoring it warns
```

Use `try_X` wherever the size comes from runtime input (a parse, a protocol
frame, a sensor burst); use `X` where overflow would mean your capacity
arithmetic is wrong and you want to find out immediately. A `bool` that answers a
*question* rather than reporting a failure keeps its plain name and may be
ignored — `erase(key)` ("was it there"), `contains`, `empty`, `full`.

The full rule, including why `try_assign` needs a forward iterator, is
[SCOPE.md §9](SCOPE.md#9-the-recoverable-api-contract). It is machine-checked
by the `api-contract` job, not just written down.

## Function objects

- [`fixed_function`](../include/metl/fixed_function.hpp) — SBO function with
  `noexcept` signature and `fixed_any_invocable`; a callable whose move can
  throw is a compile error.
- [`function_ref`](../include/metl/function_ref.hpp) — non-owning callable
  (**lvalue callables only** — rvalue temporaries are rejected to avoid
  dangling).
- [`delegate`](../include/metl/delegate.hpp),
  [`event_dispatcher`](../include/metl/event_dispatcher.hpp).

## Memory

- [`intrusive_ptr`](../include/metl/intrusive_ptr.hpp) with CRTP refcount base.
- [`arena_allocator`](../include/metl/arena_allocator.hpp),
  [`monotonic_buffer`](../include/metl/monotonic_buffer.hpp)
  (typed arrays: `monotonic_buffer::try_allocate_n<T>`).
- [`object_pool`](../include/metl/object_pool.hpp).
- [`handle_pool`](../include/metl/handle_pool.hpp) +
  [`versioned_handle`](../include/metl/versioned_handle.hpp) — slot pool addressed
  by a 32-bit `{index, generation}` handle instead of a pointer: O(1)
  allocation, and use-after-free is *detected* (a stale handle resolves to
  `nullptr`) rather than undefined.

Worked example: [`examples/allocators.cpp`](../examples/allocators.cpp)
(`monotonic_buffer` per-tick scratch + `arena_allocator` LIFO mark/rewind) and
[`examples/shared_packet.cpp`](../examples/shared_packet.cpp) (`intrusive_ptr` over `object_pool`).

## Concurrency

- [`spsc_queue`](../include/metl/spsc_queue.hpp).
- [`spsc_byte_ring`](../include/metl/spsc_byte_ring.hpp) — SPSC byte ring that hands
  out **contiguous spans**, so a driver fills or drains it in place instead of
  byte at a time. The one thing `ring_buffer` cannot do: its `as_spans()` shows
  the elements it holds, not its free space, so a peripheral has nowhere to
  write. It does
  **no** cache maintenance — see the header before pointing DMA at it.
- [`mpmc_queue`](../include/metl/mpmc_queue.hpp) — bounded lock-free multi-producer /
  multi-consumer queue (sequence numbers, no double-width CAS). Requires a
  hardware CAS; **prefer `spsc_queue` when the roles are fixed**, and see the
  header for measured contention behaviour.
- [`guarded<T, Lock>`](../include/metl/lock.hpp) with `irq_lock` / `null_lock` —
  an explicit critical section that can span a compound operation, rather than a
  per-operation lock inside each container. `irq_lock` saves and restores
  `PRIMASK`, which is the only correct lock between an ISR and the main loop on a
  single-core MCU.
- [`wait.hpp`](../include/metl/wait.hpp) — `cpu_relax()` (spin hint: `PAUSE`/`YIELD`)
  and `wait_for_event()`/`send_event()` (ARM `WFE`/`SEV`) kept deliberately
  separate: on Cortex-M a `cpu_relax()` spin burns the same current as a busy
  loop, so idling needs the event pair.
- [`atomic_handle`](../include/metl/atomic_handle.hpp) — lock-free atomic cell for a
  `versioned_handle`; the generation counter lives in the same word as the index,
  so a plain 32-bit CAS is ABA-safe with no double-width CAS and no pointer-bit
  stuffing. Requires a hardware CAS (ARMv7-M and up); on Cortex-M0 the
  `static_assert` fires rather than degrading silently.
- [`tick_extender`](../include/metl/tick_extender.hpp) — widens a wrapping hardware
  counter into a monotonic 64-bit tick, safely across an ISR and the main loop:
  the tick `coro::deadline_scheduler` needs.
- [`once_flag` / `try_call_once`](../include/metl/once_flag.hpp) — one-time
  initialization that never waits and never masks interrupts around the
  initializer: an ISR that reaches it mid-initialization gets `false` instead of
  re-entering, where a function-local static is built twice or traps. Worked
  example: [`examples/lazy_driver.cpp`](../examples/lazy_driver.cpp).
- [`atomic_ref`](../include/metl/atomic_ref.hpp).

Worked example: [`examples/spsc_isr.cpp`](../examples/spsc_isr.cpp)
(ISR-to-main-loop `spsc_queue` pattern) and
[`examples/shared_events.cpp`](../examples/shared_events.cpp) (`guarded` + `irq_lock`).

## Coroutines / cooperative tasks

- [`coro/protothread`](../include/metl/coro/protothread.hpp),
  [`coro/stepper`](../include/metl/coro/stepper.hpp),
  [`coro/scheduler`](../include/metl/coro/scheduler.hpp) (round-robin),
  [`coro/deadline_scheduler`](../include/metl/coro/deadline_scheduler.hpp)
  (earliest deadline first).

Worked examples: [`examples/coroutine_task.cpp`](../examples/coroutine_task.cpp),
[`examples/deadline_tasks.cpp`](../examples/deadline_tasks.cpp).

## Utility

- [`scope_exit`](../include/metl/scope_exit.hpp),
  [`fsm`](../include/metl/fsm.hpp),
  [`lookup_table`](../include/metl/lookup_table.hpp).
- [`bitset`](../include/metl/bitset.hpp) — N bits packed into 32-bit words, every
  operation `constexpr` and `noexcept`, with find-first and find-next in place of
  a per-bit loop.
- [`bit`](../include/metl/bit.hpp),
  [`endian`](../include/metl/endian.hpp).
- [`crc8`](../include/metl/crc8.hpp),
  [`crc16`](../include/metl/crc16.hpp),
  [`crc32`](../include/metl/crc32.hpp).

Worked examples: [`examples/blinky_fsm.cpp`](../examples/blinky_fsm.cpp) (`fsm`),
[`examples/command_dispatch.cpp`](../examples/command_dispatch.cpp) (`lookup_table`, `crc32`, `endian`).

## Embedded

- [`mmio`](../include/metl/mmio.hpp),
  [`bitfield`](../include/metl/bitfield.hpp),
  [`register_access`](../include/metl/register_access.hpp).

Worked example: [`examples/mmio_peripheral.cpp`](../examples/mmio_peripheral.cpp)
(a fake memory-mapped UART).

## Configuration

- [`config.hpp`](../include/metl/config.hpp) — the `METL_*` macros a build may
  set: `METL_HARDENING` (which precondition checks stay compiled in) and
  `METL_CRC_TABLE` (nibble-table or bit-at-a-time CRC), `METL_ASSERT_STRINGS`
  (keep or drop the text of a failed check) and
  `METL_INTRUSIVE_PTR_TRIVIAL_ABI` (under Clang, pass `intrusive_ptr` in a register), plus
  the check macros
  it defines — `METL_ASSERT` / `METL_DASSERT`, which the hardening level
  controls, and `METL_HARDEN`, which is always on (these cannot be predefined:
  doing so is an `#error`). Set them identically in
  every translation unit, and compile every translation unit with the same C++
  standard (`-std`): some types change their members or inline functions under
  C++20. The hardening level and the exception mode are also part of every
  METL symbol's namespace ([`detail/abi.hpp`](../include/metl/detail/abi.hpp)), so
  a library function that takes a METL type fails to link into an application
  that disagrees on them, instead of running the other's checks. One that only
  returns a METL type still links, so build both sides alike.
- [`assert.hpp`](../include/metl/assert.hpp) — `set_assert_handler`, to log or
  record a failed check before the unconditional `abort()`. What a product does
  there: [When a check fails](ASSERT_HANDLER.md).
