<a id="readme-top"></a>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/metl-logo-dark.svg">
    <img src="docs/assets/metl-logo-light.svg" alt="METL — Modern Embedded Template Library" width="310">
  </picture>
</p>

<p align="center">
  Header-only C++17 for firmware: no heap, no exceptions, no RTTI, fixed capacity.
</p>

<p align="center">
  <a href="https://github.com/hawk90/metl/releases"><img src="https://img.shields.io/github/v/release/hawk90/metl?include_prereleases&amp;sort=semver&amp;style=for-the-badge&amp;logo=github&amp;logoColor=white&amp;color=orange" alt="Release"></a>
  <a href="#platform-support-matrix"><img src="https://img.shields.io/badge/C%2B%2B-17%20%7C%2020%20%7C%2023%20%7C%2026-00599C?style=for-the-badge&amp;logo=cplusplus&amp;logoColor=white" alt="C++17 | 20 | 23 | 26"></a>
  <a href="#platform-support-matrix"><img src="https://img.shields.io/badge/Cortex--M-M0%20%7C%20M3%20%7C%20M4%20%7C%20M7-0091BD?style=for-the-badge&amp;logo=arm&amp;logoColor=white" alt="Cortex-M0 | M3 | M4 | M7"></a>
</p>

<p align="center">
  <a href="https://github.com/hawk90/metl/actions/workflows/main.yml"><img src="https://img.shields.io/github/actions/workflow/status/hawk90/metl/main.yml?branch=main&amp;style=flat-square&amp;label=CI" alt="CI"></a>
  <a href="https://codecov.io/gh/hawk90/metl"><img src="https://img.shields.io/codecov/c/github/hawk90/metl?style=flat-square&amp;logo=codecov&amp;logoColor=white" alt="Coverage"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-Apache--2.0-green?style=flat-square" alt="License: Apache 2.0"></a>
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="docs/CHOOSING.md">Choosing a container</a> ·
  <a href="docs/COOKBOOK.md">Cookbook</a> ·
  <a href="docs/SCOPE.md">Scope</a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

## Overview

METL is a header-only C++17 library that provides STL-like building blocks
designed for deterministic, embedded-oriented systems. It targets bare-metal
firmware, real-time control loops, and resource-constrained applications where
hidden allocations, exceptions, and RTTI are unacceptable, while remaining
fully usable on host platforms for development and testing.

## Highlights

- Header-only; drop the `include/` directory into any project.
- **C++17 baseline**, with no compiler extensions required. C++20, C++23 and
  C++26 are built and tested in CI as well, and on a C++20 toolchain `optional`,
  `expected` and the `parse` functions become genuinely constant-evaluable, so a
  table of text can be parsed at build time — the library detects that through
  `__cpp_lib_constexpr_dynamic_alloc` rather than the language version, so it
  degrades correctly on a C++20 compiler with an older standard library.
- No heap, no RTTI, and no exceptions of its own.
- Deterministic, fixed-capacity data structures and allocators.
- Bazel-style CMake helpers for libraries, tests, benchmarks, and binaries.
- Clean under AddressSanitizer and UndefinedBehaviorSanitizer with
  `-Werror` enabled.
- **The test suite runs under emulation on Cortex-M3/M4/M7** (and as an ARMv6-M
  build for M0), not just cross-compiles — see
  [Platform support matrix](#platform-support-matrix).

## Quick start

```cpp
#include <metl/fixed_vector.hpp>
#include <metl/optional.hpp>

metl::optional<int> first_even(metl::span<const int> xs) {
    for (int x : xs) {
        if (x % 2 == 0) return x;
    }
    return metl::nullopt;
}

int main() {
    metl::fixed_vector<int, 8> v;
    v.push_back(1);
    v.push_back(4);
    v.push_back(9);

    if (auto x = first_even(v)) {
        return *x;
    }
    return -1;
}
```

## Modules

> **New here?** [**docs/CHOOSING.md**](docs/CHOOSING.md) is organised by what you
> are trying to do — "I need a FIFO", "I need to move bytes from an ISR" — and says
> when *not* to use each type. The list below is the reference; that page is the
> way in. It also has the table of
> [what each operation invalidates](docs/CHOOSING.md#what-an-operation-invalidates)
> -- which differs from `std` for the flat containers and the rings.

Core types

- [`span`](include/metl/span.hpp) — non-owning contiguous view.
- [`optional`](include/metl/optional.hpp) — value-or-empty with monadic ops.
- [`expected`](include/metl/expected.hpp) — value-or-error, including `void`.
- One of several alternatives: use `std::variant`;
  [CHOOSING.md](docs/CHOOSING.md#i-need-to-return-something-that-might-not-exist-or-might-fail)
  shows how to check before `std::get` without exceptions.
- [`in_place`](include/metl/in_place.hpp) — in-place construction tags.
- [`type_traits`](include/metl/type_traits.hpp) — `storage_for<T>` and
  `remove_cvref_t<T>`.
- [`hash`](include/metl/hash.hpp) — FNV-1a hashing and `hash_combine`.

Error handling without exceptions — worked example:
[`examples/error_handling.cpp`](examples/error_handling.cpp)
(`expected` + `optional` + `std::variant`).

> Contract note: `optional::value()` and `expected::value()` **assert** (abort)
> on the empty / error case — there is no `bad_*_access` exception. Check
> `has_value()` first, or use `value_or` / `find`.

Containers

- [`fixed_vector`](include/metl/fixed_vector.hpp),
  [`fixed_string`](include/metl/fixed_string.hpp).
- [`format`](include/metl/format.hpp) — bounded integer-to-text (decimal, signed,
  hex with optional zero padding) for logs and protocol fields. No `<cstdio>`, no
  format-string parser, and the scratch buffer is the caller's.
- [`parse`](include/metl/parse.hpp) — the mirror: bounded text-to-integer for
  fields arriving off a wire. Takes a `span`, never a `const char*`, and reports
  an out-of-range value instead of wrapping it. No `<charconv>`, no `strtol`.
- [`fixed_queue`](include/metl/fixed_queue.hpp),
  [`fixed_stack`](include/metl/fixed_stack.hpp),
  [`fixed_deque`](include/metl/fixed_deque.hpp).
- [`ring_buffer`](include/metl/ring_buffer.hpp).
- [`fixed_priority_queue`](include/metl/fixed_priority_queue.hpp) — bounded binary
  heap; max-heap by default, `std::greater<T>` for the min-heap deadlines want.
- [`flat_map`](include/metl/flat_map.hpp),
  [`flat_set`](include/metl/flat_set.hpp).
- [`static_unordered_map`](include/metl/static_unordered_map.hpp),
  [`static_unordered_set`](include/metl/static_unordered_set.hpp).
- [`intrusive_list`](include/metl/intrusive_list.hpp),
  [`intrusive_forward_list`](include/metl/intrusive_forward_list.hpp) — link
  objects the caller owns, with no capacity and no storage. The hook records its
  list, so destroying a linked element, linking it twice or erasing it through
  another list stops the program at every hardening level.

Worked example: [`examples/containers.cpp`](examples/containers.cpp)
(`fixed_vector` + `flat_map` + `ring_buffer`).

**Every operation that can run out of capacity comes in two forms.** `X(...)`
treats "full" as a programming error and asserts; `try_X(...)` treats it as a
normal outcome, reports it by return value, and leaves the container **exactly as
it was** — never half-applied. The one known exception,
`mpmc_queue::try_emplace` with a constructor that can throw, is described in
[SCOPE.md §9](docs/SCOPE.md#r1--the-pair).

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
[SCOPE.md §9](docs/SCOPE.md#9-the-recoverable-api-contract). It is machine-checked
by the `api-contract` job, not just written down.

Function objects

- [`fixed_function`](include/metl/fixed_function.hpp) — SBO function with
  `noexcept` signature and `fixed_any_invocable`; a callable whose move can
  throw is a compile error.
- [`function_ref`](include/metl/function_ref.hpp) — non-owning callable
  (**lvalue callables only** — rvalue temporaries are rejected to avoid
  dangling).
- [`delegate`](include/metl/delegate.hpp),
  [`event_dispatcher`](include/metl/event_dispatcher.hpp).

Memory

- [`intrusive_ptr`](include/metl/intrusive_ptr.hpp) with CRTP refcount base.
- [`arena_allocator`](include/metl/arena_allocator.hpp),
  [`monotonic_buffer`](include/metl/monotonic_buffer.hpp)
  (typed arrays: `monotonic_buffer::try_allocate_n<T>`).
- [`object_pool`](include/metl/object_pool.hpp).
- [`handle_pool`](include/metl/handle_pool.hpp) +
  [`versioned_handle`](include/metl/versioned_handle.hpp) — slot pool addressed
  by a 32-bit `{index, generation}` handle instead of a pointer: O(1)
  allocation, and use-after-free is *detected* (a stale handle resolves to
  `nullptr`) rather than undefined.

Worked example: [`examples/allocators.cpp`](examples/allocators.cpp)
(`monotonic_buffer` per-tick scratch + `arena_allocator` LIFO mark/rewind).

Concurrency

- [`spsc_queue`](include/metl/spsc_queue.hpp).
- [`spsc_byte_ring`](include/metl/spsc_byte_ring.hpp) — SPSC byte ring that hands
  out **contiguous spans**, so a driver fills or drains it in place instead of
  byte at a time. The one thing `ring_buffer` cannot do: its `as_spans()` shows
  the elements it holds, not its free space, so a peripheral has nowhere to
  write. It does
  **no** cache maintenance — see the header before pointing DMA at it.
- [`mpmc_queue`](include/metl/mpmc_queue.hpp) — bounded lock-free multi-producer /
  multi-consumer queue (sequence numbers, no double-width CAS). Requires a
  hardware CAS; **prefer `spsc_queue` when the roles are fixed**, and see the
  header for measured contention behaviour.
- [`guarded<T, Lock>`](include/metl/lock.hpp) with `irq_lock` / `null_lock` —
  an explicit critical section that can span a compound operation, rather than a
  per-operation lock inside each container. `irq_lock` saves and restores
  `PRIMASK`, which is the only correct lock between an ISR and the main loop on a
  single-core MCU.
- [`wait.hpp`](include/metl/wait.hpp) — `cpu_relax()` (spin hint: `PAUSE`/`YIELD`)
  and `wait_for_event()`/`send_event()` (ARM `WFE`/`SEV`) kept deliberately
  separate: on Cortex-M a `cpu_relax()` spin burns the same current as a busy
  loop, so idling needs the event pair.
- [`atomic_handle`](include/metl/atomic_handle.hpp) — lock-free atomic cell for a
  `versioned_handle`; the generation counter lives in the same word as the index,
  so a plain 32-bit CAS is ABA-safe with no double-width CAS and no pointer-bit
  stuffing. Requires a hardware CAS (ARMv7-M and up); on Cortex-M0 the
  `static_assert` fires rather than degrading silently.
- [`tick_extender`](include/metl/tick_extender.hpp) — widens a wrapping hardware
  counter into a monotonic 64-bit tick, safely across an ISR and the main loop:
  the tick `coro::deadline_scheduler` needs.
- [`once_flag` / `try_call_once`](include/metl/once_flag.hpp) — one-time
  initialization that never waits and never masks interrupts around the
  initializer: an ISR that reaches it mid-initialization gets `false` instead of
  re-entering, where a function-local static is built twice or traps. Worked
  example: [`examples/lazy_driver.cpp`](examples/lazy_driver.cpp).
- [`atomic_ref`](include/metl/atomic_ref.hpp).

Worked example: [`examples/spsc_isr.cpp`](examples/spsc_isr.cpp)
(ISR-to-main-loop `spsc_queue` pattern).

Coroutines / cooperative tasks

- [`coro/protothread`](include/metl/coro/protothread.hpp),
  [`coro/stepper`](include/metl/coro/stepper.hpp),
  [`coro/scheduler`](include/metl/coro/scheduler.hpp) (round-robin),
  [`coro/deadline_scheduler`](include/metl/coro/deadline_scheduler.hpp)
  (earliest deadline first).

Worked examples: [`examples/coroutine_task.cpp`](examples/coroutine_task.cpp),
[`examples/deadline_tasks.cpp`](examples/deadline_tasks.cpp).

Utility

- [`scope_exit`](include/metl/scope_exit.hpp),
  [`fsm`](include/metl/fsm.hpp),
  [`lookup_table`](include/metl/lookup_table.hpp).
- [`bitset`](include/metl/bitset.hpp) — N bits packed into 32-bit words, every
  operation `constexpr` and `noexcept`, with find-first and find-next in place of
  a per-bit loop.
- [`bit`](include/metl/bit.hpp),
  [`endian`](include/metl/endian.hpp).
- [`crc8`](include/metl/crc8.hpp),
  [`crc16`](include/metl/crc16.hpp),
  [`crc32`](include/metl/crc32.hpp).

Worked example (`fsm`): [`examples/blinky_fsm.cpp`](examples/blinky_fsm.cpp).

Embedded

- [`mmio`](include/metl/mmio.hpp),
  [`bitfield`](include/metl/bitfield.hpp),
  [`register_access`](include/metl/register_access.hpp).

Worked example: [`examples/mmio_peripheral.cpp`](examples/mmio_peripheral.cpp)
(a fake memory-mapped UART).

Configuration

- [`config.hpp`](include/metl/config.hpp) — the `METL_*` macros a build may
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
  METL symbol's namespace ([`detail/abi.hpp`](include/metl/detail/abi.hpp)), so
  a library function that takes a METL type fails to link into an application
  that disagrees on them, instead of running the other's checks. One that only
  returns a METL type still links, so build both sides alike.
- [`assert.hpp`](include/metl/assert.hpp) — `set_assert_handler`, to log or
  record a failed check before the unconditional `abort()`.

## Documentation

- **[Scope](docs/SCOPE.md)** — what belongs in METL and what does not, stated as
  five invariants (no heap; no exceptions/RTTI; deterministic; header-only C++17;
  self-contained headers) rather than a target list. Also the tier definitions,
  the progress-guarantee vocabulary used throughout the headers, and the rule
  that a tier and its CI job arrive in the same PR. **Read this before opening a
  PR.**
- **[Cookbook](docs/COOKBOOK.md)** — task-oriented recipes (fixed-capacity
  vector, error handling without exceptions, ISR↔main-loop SPSC queue,
  memory-mapped registers, a small FSM, …). Every section links a
  compiled example.
- **[Examples](examples/)** — self-contained, `main()`-returning-0 programs,
  each compiled under `-Wall -Wextra -Werror -std=c++17` and run in CI:

  | Example | Modules |
  | --- | --- |
  | [`containers.cpp`](examples/containers.cpp) | `fixed_vector`, `flat_map`, `ring_buffer` |
  | [`allocators.cpp`](examples/allocators.cpp) | `arena_allocator`, `monotonic_buffer` |
  | [`spsc_isr.cpp`](examples/spsc_isr.cpp) | `spsc_queue` (ISR pattern) |
  | [`lazy_driver.cpp`](examples/lazy_driver.cpp) | `once_flag`, `try_call_once` (a driver built on first use, reached from its ISR) |
  | [`uart_byte_ring.cpp`](examples/uart_byte_ring.cpp) | `spsc_byte_ring` (zero-copy driver region, wrap) |
  | [`mmio_peripheral.cpp`](examples/mmio_peripheral.cpp) | `mmio`, `register_access`, `bitfield` |
  | [`error_handling.cpp`](examples/error_handling.cpp) | `expected`, `optional`, `std::variant` |
  | [`callbacks.cpp`](examples/callbacks.cpp) | `function_ref`, `delegate`, `fixed_function`, `event_dispatcher`, `scope_exit` |
  | [`handles_and_pools.cpp`](examples/handles_and_pools.cpp) | `object_pool`, `handle_pool` (a stale pointer against a stale handle) |
  | [`log_line.cpp`](examples/log_line.cpp) | `format`, `fixed_string` (diagnostics without stdio) |
  | [`wire_values.cpp`](examples/wire_values.cpp) | `parse` (telemetry fields, boundary refusal, fixed point) |
  | [`coroutine_task.cpp`](examples/coroutine_task.cpp) | `coro/protothread` |
  | [`deadline_tasks.cpp`](examples/deadline_tasks.cpp) | `coro/deadline_scheduler`, `fixed_priority_queue` |
  | [`tick_extender.cpp`](examples/tick_extender.cpp) | `tick_extender`, `coro/deadline_scheduler` (deadlines across a timer wrap) |
  | [`armed_timers.cpp`](examples/armed_timers.cpp) | `intrusive_list` (a timer in two lists, O(1) cancel) |
  | [`driver_registry.cpp`](examples/driver_registry.cpp) | `intrusive_forward_list` (drivers registering across translation units) |
  | [`blinky_fsm.cpp`](examples/blinky_fsm.cpp) | `fsm`, `mmio`, `delegate` |
  | [`can_frame_parser.cpp`](examples/can_frame_parser.cpp) | `bitfield`, `crc16`, `span`, `expected` |
  | [`sensor_pipeline.cpp`](examples/sensor_pipeline.cpp) | `spsc_queue`→`ring_buffer`→`fixed_vector` (threaded) |

  Build and run them with:

  ```sh
  cmake -B build -S . -DMETL_BUILD_EXAMPLES=ON
  cmake --build build -j
  ctest --test-dir build -R metl_example --output-on-failure
  ```

- **API reference (Doxygen)** — generate HTML from the public headers:

  ```sh
  cmake -B build -S .
  cmake --build build --target metl_docs   # requires doxygen; output in build/docs/html
  ```

- **Non-standard contracts** — a few types deliberately diverge from `std::`
  (asserting accessors, no `flat_map::operator[]`, lvalue-only
  `function_ref`). See the
  [contracts table in the Cookbook](docs/COOKBOOK.md#non-standard-contracts-you-must-know).

## Build & test

```sh
cmake -B build -S . -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
ctest --test-dir build -j
```

With sanitizers and warnings-as-errors:

```sh
cmake -B build -S . -DMETL_ENABLE_ASAN=ON -DMETL_ENABLE_UBSAN=ON -DMETL_WARNINGS_AS_ERRORS=ON
cmake --build build -j
ctest --test-dir build -j
```

With CMake older than 3.20, run `ctest` inside the build directory.

## CMake integration

METL is header-only: there is nothing to link. Three ways to get the
`metl::metl` target:

```cmake
# 1. A copy or git submodule in your tree
add_subdirectory(third_party/metl)

# 2. Fetched at configure time; pin a tag
include(FetchContent)
FetchContent_Declare(metl
  GIT_REPOSITORY https://github.com/hawk90/metl.git
  GIT_TAG        v2.0.0-rc.1)
FetchContent_MakeAvailable(metl)

# 3. Installed: cmake -B build && cmake --install build --prefix <dir>
find_package(metl CONFIG REQUIRED)
```

Then, whichever you chose:

```cmake
add_executable(app main.cpp)
target_link_libraries(app PRIVATE metl::metl)
```

## Hardening level

Which precondition checks METL compiles in is one decision for the whole
program: `0` (none but the always-on ones), `1` (fast, the default) or `2`
(debug). Set it where the build is configured, not per target:

| Build | Setting |
| --- | --- |
| CMake | `set(METL_HARDENING_LEVEL 2)` before `find_package(metl)` or `add_subdirectory`, or `-DMETL_HARDENING_LEVEL=2` |
| Zephyr | `CONFIG_METL_HARDENING_DEBUG=y` in `prj.conf` (or `_FAST`, `_NONE`) |
| ESP-IDF | `idf.py menuconfig`, "METL"; or `CONFIG_METL_HARDENING_DEBUG=y` in `sdkconfig.defaults` |
| Conan | `-o "metl/*:hardening_level=2"` |
| Anything else | `-DMETL_PROJECT_HARDENING=2` for every file |

Everything that uses METL then gets that level, and a target that defines
`METL_HARDENING` to another value does not compile. Installing METL with
`-DMETL_HARDENING_LEVEL=2` records the level in the package, for an SDK whose
libraries were built with it.

Without this setting each target may define `METL_HARDENING` itself. The linker
then catches a disagreement only where a function takes a METL type, not where
it only returns one.

## Conan

```bash
conan create .            # from a checkout
```

The recipe exports the same `metl::metl` target as the CMake install, so the
consumer side is identical either way, and it rejects a pre-C++17 profile at
configure time rather than failing inside a header. `test_package/` builds
against the packaged headers on every CI run.

## Single-header build

`tools/amalgamate.py` flattens the stable public headers (the umbrella
`metl/metl.hpp`) into one file:

```bash
python3 tools/amalgamate.py -o metl-single.hpp
```

```cpp
#include "metl-single.hpp"
```

It is generated from the real headers rather than maintained alongside them, so
it cannot drift — and it is not a reduced subset: CI redirects every
`metl/*.hpp` at the amalgamated file and runs the **whole test suite** through
it. That file is attached to each GitHub Release; the `amalgamation` job builds
it for every pull request that changes more than Markdown.

## Zephyr

METL ships as a header-only [Zephyr module](https://docs.zephyrproject.org/latest/develop/modules.html).
The module manifest (`zephyr/module.yml`) plus a tiny CMake/Kconfig shim
(`zephyr/CMakeLists.txt`, `zephyr/Kconfig`) expose METL's `include/` directory
to Zephyr applications — no sources are compiled into the RTOS image
(interface-only module).

Enable it from an application's `prj.conf`:

```conf
CONFIG_CPP=y
CONFIG_STD_CPP17=y
CONFIG_METL=y
# metl is exception-free / RTTI-free; keep both OFF (Zephyr default).
CONFIG_CPP_EXCEPTIONS=n
CONFIG_CPP_RTTI=n
```

Point Zephyr at this checkout as an extra module and build the bundled sample
([`samples/zephyr/metl_hello`](samples/zephyr/metl_hello)):

```sh
# From an initialized Zephyr workspace (west + Zephyr SDK):
west build -b qemu_cortex_m3 samples/zephyr/metl_hello \
  -- -DEXTRA_ZEPHYR_MODULES=/abs/path/to/metl

# Build and RUN on QEMU, asserting the sample's success sentinel:
west twister -p qemu_cortex_m3 -T samples/zephyr/metl_hello \
  -x=EXTRA_ZEPHYR_MODULES=/abs/path/to/metl
```

Alternatively, add METL to your workspace's `west.yml` manifest so `west update`
fetches it and it is discovered as a module automatically. Application code then
just includes the headers:

```cpp
#include <zephyr/kernel.h>
#include <metl/fixed_vector.hpp>
#include <metl/expected.hpp>

int main(void) {
    metl::fixed_vector<int, 8> v;
    v.push_back(42);
    printk("metl on Zephyr: %d\n", v[0]);
    return 0;
}
```

> C++ standard library note: the sample uses `CONFIG_REQUIRES_FULL_LIBCPP=y` as
> a low-risk default. METL is freestanding-friendly, so the minimal libc may
> also work for headers that don't pull in `<functional>` — see the comments in
> [`samples/zephyr/metl_hello/prj.conf`](samples/zephyr/metl_hello/prj.conf).

## ESP-IDF (ESP32)

METL ships as a header-only
[ESP-IDF component](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/build-system.html).
A component shim (`components/metl/CMakeLists.txt`) registers METL's `include/`
directory via `idf_component_register(INCLUDE_DIRS ...)` with no sources
(header-only), and an `idf_component.yml` manifest makes it consumable by the
IDF Component Manager. Any component that declares `REQUIRES metl` can then
`#include <metl/...>`.

Build the bundled sample
([`samples/esp-idf/metl_hello`](samples/esp-idf/metl_hello)) — its top-level
`CMakeLists.txt` adds this repo's `components/` directory via
`EXTRA_COMPONENT_DIRS`, and `main/` declares `REQUIRES metl`:

```sh
# From an ESP-IDF environment (idf.py on PATH, IDF_PATH set):
cd samples/esp-idf/metl_hello
idf.py set-target esp32       # or esp32c3 (RISC-V), esp32s3, ...
idf.py build
```

Application code just includes the headers; ESP-IDF compiles `.cpp` as C++17
or later by default and calls `app_main()` (which needs C linkage):

```cpp
#include <cstdio>
#include <metl/fixed_vector.hpp>
#include <metl/expected.hpp>

extern "C" void app_main(void) {
    metl::fixed_vector<int, 8> v;
    v.push_back(42);
    std::printf("metl on ESP-IDF: %d\n", v[0]);
}
```

To consume METL from your own IDF project without vendoring it, point
`EXTRA_COMPONENT_DIRS` at this checkout's `components/` directory, or add a local
`path:` dependency on `components/metl` in your `main/idf_component.yml`.

> The `esp-idf` CI job builds the sample for `esp32` and `esp32c3` in the
> official Espressif Docker image, and is **blocking**.

## Compatibility matrix

| Toolchain         | Minimum version       |
| ----------------- | --------------------- |
| GCC               | 9                     |
| Clang             | 11                    |
| MSVC              | 19.29 (VS 2019 16.11) |
| arm-none-eabi-gcc | 10                    |

**CI builds with every floor.** The `compiler-floors` job builds METL and runs
its tests with GCC 9, Clang 11 and MSVC 19.29, and builds the embedded smoke
test for Cortex-M0 and Cortex-M4 with arm-none-eabi-gcc 10. GCC 9, Clang 11 and
arm-none-eabi-gcc 10 come from the Ubuntu 20.04 or 22.04 packages, and the GCC 9
and Clang 11 builds configure with CMake 3.16, the minimum `CMakeLists.txt`
declares. Clang 11 skips the stack-frame check, which needs `-fstack-usage`
(Clang 13). MSVC 19.29 is the v142 toolset of the Windows runner's Visual
Studio, and VS 2019 16.11 is the one VS 2019 release Microsoft still services.
Older MSVC is not supported.

Most other jobs use the compilers of the pinned runner images
(`ubuntu-26.04`, `macos-26`, `windows-2025`; see
[`ci.yml`](.github/workflows/ci.yml)).

**CI also builds with the newest Clang.** The runner images' Clang is older
than the newest release (21 on `ubuntu-26.04`), so the `compiler-ceiling` job
builds METL and runs its tests, warnings as errors, with Clang 23.1.3 from
LLVM's release archive, checked against its published SHA-256.

**Language standard: C++17 is the baseline and is what these minimums are for.**
Building as C++20 is also verified in CI, under Clang and GCC
(`config-matrix / cxx20`, `cxx20-gcc`), and is supported, but not required —
deliberately. Requiring it would raise the GCC
floor and drop IAR EWARM (listed below) and older vendor SDKs, and there is
currently no METL feature that needs it. What C++20 adds is detected at compile
time and leaves the C++17 build as it is:
- constant evaluation of `optional` and `expected` (construction and const
  access) and of the `parse` functions, keyed on the standard library's
  feature-test macro rather than on the language version;
- `operator<=>` on `fixed_vector`, `fixed_string` and `optional`;
- `std::ranges` interop: `span` is a borrowed range and a view, and
  `fixed_vector`'s `assign` and `insert` take a C++20 view's iterators.

Tested targets:

- Cortex-M0, Cortex-M3, Cortex-M4, Cortex-M7
- RISC-V: 32-bit through an ESP-IDF build for the ESP32-C3, 64-bit as a
  syntax check. Neither runs; see the table below.
- Hosts, for development and testing: x86-64 Linux and Windows, AArch64
  macOS. Each is supported; see [Host platforms](docs/SCOPE.md#host-platforms).

Cortex-A is not exercised by any CI job.

## Platform support matrix

What CI actually exercises versus what is supported-but-not-automatically-verified.
"CI-verified" means a job in [`.github/workflows/ci.yml`](.github/workflows/ci.yml)
builds (and, where noted, runs) METL on that platform on every pull request that
changes more than Markdown, and nightly on `main`. A failed nightly run opens an issue.

### CI-verified

| Area | Platform / config | What CI does | Job |
| --- | --- | --- | --- |
| Host | Linux × gcc / clang and macOS × clang, each × Debug / Release / MinSizeRel; Windows × MSVC × Debug / Release, `/WX`, with the examples | build + `ctest` | `host-test` |
| Host hardening | Release **+ `-Werror`** (clang **and gcc**) | build + `ctest` (NDEBUG warning gate) | `release-werror` |
| Host LTO | Release + IPO/LTO | build + `ctest` | `lto` |
| Sanitizers | Linux / clang — ASan+UBSan (Debug; again at `METL_HARDENING=0`; again optimized), TSan (Debug, `-Werror`) | build + `ctest` (incl. threaded tests) | `sanitizers` |
| ARM Cortex-M (gcc) | Cortex-M0/M3/M4/M7, freestanding | cross-compile + code size | `arm-cross` |
| **ARM Cortex-M (run)** | **Cortex-M3 / M4 / M7 under qemu-system-arm** (mps2-an385 / an386 / an500) | **cross-compile + RUN the test suite** — every test except the deny-list in [`tools/run_qemu_tests.py`](tools/run_qemu_tests.py), each entry with its reason (threads, exceptions, host runtime) | `qemu-conformance` |
| ARM Cortex-M0 (run) | an **ARMv6-M build** executed on the AN385's ARMv7-M core — QEMU has no M0 board | runs the same suite, except that the test files that need a compare-and-swap (`mpmc_queue`, `atomic_handle`, the atomic `intrusive_ptr` counter, `atomic_ref`'s read-modify-write) must *fail to compile*. Proves the M0 **build** runs, **not** that an M0 **core** runs it: core-level differences (unaligned access, absent VTOR) are out of scope, which is why the interrupt tests skip themselves there | `qemu-conformance` |
| ARM Cortex-M (clang) | cortex-m4, `arm-none-eabi` target | second frontend, `-fsyntax-only` | `cross-syntax` (`arm-cross-clang / cortex-m4`) |
| ARM Cortex-M0 (clang) | cortex-m0, `arm-none-eabi` target | builds the ISR-facing index operations at `-O2`; a call to any `__atomic_*` library function fails | `cross-syntax` (`arm-cross-clang / cortex-m0`) |
| RISC-V | rv64 (linux-gnu g++) | freestanding `-fsyntax-only` | `cross-syntax` (`riscv-cross / rv64`) |
| Xtensa (ESP32) | ESP-IDF component, `esp32` target | `idf.py build` (Docker) | `esp-idf` |
| RISC-V (ESP32-C3) | ESP-IDF component, `esp32c3` target | `idf.py build` (Docker) | `esp-idf` |
| Big-endian | powerpc64 (BE) | build headers + build & **run** endian test under qemu-user | `big-endian` |
| Bare-metal libc (link) | Cortex-M3 + newlib-nano (nosys) | compile + **link** + size | `newlib-link` |
| Bare-metal libc (run) | Cortex-M3 + picolibc, mps2-an385 | link + **run** under qemu-system-arm (semihosting) | `picolibc-qemu` |
| Zephyr RTOS | qemu_cortex_m3 module build + run | `west build` + twister **run** (QEMU) | `zephyr` |
| No heap / no exceptions / no RTTI | Cortex-M0/M3/M4/M7, newlib-nano | link + **audit the image's symbol table**; a deliberate canary must fail it; a public header outside the probes must be listed with a reason | `invariants`, `api-contract` |
| Type layout | Cortex-M0/M3/M4/M7 | `sizeof`, `alignof` and named member offsets match their recorded rows, and a row can't change in a minor or patch release unless listed | `invariants`, `api-contract` |
| Lock-free capability | Cortex-M0/M3/M4/M7 | the trait must match the target **and** the opposite expectation must not compile | `handle-atomics` |
| Non-default configs | `METL_CRC_TABLE=0`, **`-std=c++20`**, **`c++23`**, **`c++26`**, `-fno-exceptions` | build + `ctest` for each, the C++20/23/26 and `-fno-exceptions` legs under Clang and GCC (`#if` arms nothing else compiles) | `config-matrix` |
| Coverage | host, Clang source-based | `include/metl` line + branch coverage against a floor, and MC/DC reported without one; the line and branch report is shown on [Codecov](https://codecov.io/gh/hawk90/metl), display only. Every missed or partial line is either tested or listed with its reason in `tools/coverage_records.txt` (such as code evaluated only at compile time, or an unreachable defensive branch); an unlisted one fails | `coverage` |
| Benchmarks | host | build + run each suite (`--quick`); instructions executed per benchmark, counted under cachegrind, against a budget (`tools/check_instructions.py`); wall-clock numbers are informational only | `bench-smoke` |
| Code size and RAM | Cortex-M0/M3/M4/M7, `-Os` | code, constants, static RAM including TLS and deepest stack frame of the probes against per-target budgets (`tools/check_size.py`, `tools/check_stack.py`); under QEMU, the runtime stack high-water mark without and with LTO and guest instructions per benchmark region (`tools/check_qemu_probes.py`); each release attaches the measurements as `metl-X.Y.Z-measurements.json` | `invariants` |
| Header hygiene | per-header self-containment + umbrella completeness | `-fsyntax-only` per header + `ctest` | `header-checks` |
| API contract | every public header | every `try_*` is `[[nodiscard]]` and `try_` is reserved for recoverable forms; a self-test canary must still fail; a single-pass iterator must **not** compile | `api-contract` |
| Install / consume | `find_package(metl)` downstream | install + build + **run** a consumer | `install-check` |
| Conan package | `conan create` + `test_package/` | build + **run** a consumer against the *packaged* headers; a pre-C++17 profile must be refused | `conan` |
| Single-header | generated amalgamation of every stable public header | redirect every `metl/*.hpp` at it and **run the whole test suite through it** | `amalgamation` |
| Static analysis | clang-tidy, deduplicated | every finding must be listed in `tools/clang_tidy_baseline.txt`, and a listed finding that is gone must be removed | `clang-tidy` |
| Consumer warnings | clang and gcc × C++17 / C++20 | every host test, fuzz and example TU under a strict consumer warning set, as errors | `consumer-warnings` |
| Fuzzing | libFuzzer + ASan/UBSan, every `fuzz/` harness | bounded run of each harness; fails on crash, leak or timeout | `fuzz-smoke` |
| Mutation testing | host | deliberately broken library builds; every mutant must be caught by some gate (`tools/check_mutants.py`) | `mutants` |
| Security scan | CodeQL `security-and-quality` | analyse a build that **instantiates the templates**, weekly + per PR | `analyze / c-cpp` ([`codeql.yml`](.github/workflows/codeql.yml)) |
| Examples | every `examples/*.cpp`, with any further translation units of it in `examples/<name>/`, `-Wall -Wextra -Werror` | build + **run** (self-checking) | `examples` |

Cross-cutting frontends covered by the above: **GCC**, **Clang**, and **MSVC** on
host; **arm-none-eabi-gcc** and **clang** (bare-metal ARM); **RISC-V** (rv64 and
ESP32-C3); **Xtensa** (ESP32); **PowerPC64** big-endian. Build types: Debug,
Release, MinSizeRel (`-Os`), plus LTO. Runtime configs: no-exceptions, no-RTTI,
freestanding, newlib-nano and picolibc libcs.

The distinction worth drawing out: most embedded C++ libraries are *cross-compiled*
in CI. METL's test suite is **executed** under emulation — every test not on a short,
reasoned deny-list, on each of Cortex-M3, M4 and M7 and on an ARMv6-M (M0) build — so container, queue, allocator and vocabulary behaviour is verified on
the target rather than inferred from a host run. `irq_lock` in particular is
checked against a **real SysTick interrupt**: the test observes that the handler
does not run while the lock is held, after first confirming it does run when the
lock is not held.

Two portability limits were found that way:

- `intrusive_ref_counter<..., refcount_kind::atomic>` needs a lock-free
  read-modify-write, which **ARMv6-M (Cortex-M0/M0+) does not have**. This is a
  compile-time error with an explanatory message. Use
  `refcount_kind::non_atomic` there, guarding ISR-shared access with
  `metl::guarded<T, metl::irq_lock>`.
- `atomic_ref<T>` with an 8-byte `T` lowers to 64-bit atomic calls that no
  bare-metal toolchain provides. Its read-modify-write operations are a
  compile-time error there; `load` and `store` still compile and are a **link**
  failure (an undefined `__atomic_load_8`/`__atomic_store_8`) — see the header.
  Keep `T` to 4 bytes or fewer on an MCU.

> **Every job in `ci.yml` is blocking.** A job that is green every time and
> still cannot fail the pipeline reads as covered while proving nothing.

### Documented-only (not CI-verified)

METL is written to be portable to these toolchains, but there is no free public
CI that automatically verifies them. They are supported on a best-effort basis:

| Toolchain | Status | Notes |
| --- | --- | --- |
| **IAR EWARM** | Not CI-verified | Proprietary; no free public CI runner exists. METL avoids GNU-only extensions and compiles under `-Wpedantic` specifically to maximize compatibility with strict/commercial compilers, but IAR is **not** automatically exercised — treat it as supported-by-design, verify locally. |
| **ARM Compiler 6 (armclang)** | Partially proxied | Arm Compiler 6 is LLVM/Clang-based, so the `arm-cross-clang` job (clang → `arm-none-eabi`) covers the same frontend family; the exact armclang driver/CMSIS toolchain is not run in CI. |

## Design principles

- No hidden allocation — every allocation is visible at the call site.
- Explicit ownership — types describe lifetime and storage clearly.
- Deterministic execution time — no reallocation and no rehash.
- Exception-free friendly — errors are returned via `expected`-style values.
- Low-overhead abstractions — zero-cost wherever possible.
- Host and embedded parity — the same code runs in both environments, and the
  same test suite is executed in both. Where a target genuinely cannot support
  something (ARMv6-M has no lock-free read-modify-write), the difference is a
  **compile-time error naming the alternative**, never a silent behavioural
  divergence.
- Composable building blocks — small, orthogonal types over monolithic ones.

## Project layout

```text
metl/
├── CMakeLists.txt
├── cmake/
├── include/
│   └── metl/
├── conanfile.py        # Conan recipe (test_package/ is its consumer test)
├── tests/
│   └── embedded/       # freestanding probes + the QEMU runner shim
├── bench/              # micro-benchmarks (dependency-free harness)
├── fuzz/               # libFuzzer harnesses + seed corpus
├── tools/              # CI gate scripts (check_*.py), QEMU runner, amalgamation
├── test_package/
├── examples/
├── samples/
│   ├── zephyr/         # Zephyr sample app (metl_hello)
│   └── esp-idf/        # ESP-IDF sample app (metl_hello)
├── zephyr/             # Zephyr module manifest + CMake/Kconfig shim
├── components/
│   └── metl/           # ESP-IDF component shim (idf_component_register + manifest)
├── docs/
├── .clusterfuzzlite/   # ClusterFuzzLite build for continuous fuzzing
└── .github/
```

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for build instructions, code style,
sanitizer requirements, and the pull request checklist.

## License

METL is licensed under the [Apache License, Version 2.0](LICENSE).

## Status

**2.0.0-rc.1** — release candidate of 2.0. Every break planned for 2.0 is in;
until 2.0.0 the API and ABI change only if a bug fix needs it
([CHANGELOG.md](CHANGELOG.md)). The last stable release is
[1.15.0](https://github.com/hawk90/metl/releases/tag/v1.15.0); it gets no further
fixes ([SECURITY.md](SECURITY.md#supported-versions)).
METL follows [Semantic Versioning](https://semver.org/): the
public API changes incompatibly only in a new major version. "Public" means every
header under `include/metl/` except `detail/` and `exp/`, everything in namespace
`metl` except `metl::detail` and `metl::exp`, and the documented `METL_*`
configuration macros. Not covered: `metl::detail` and `include/metl/detail/`;
`metl::exp` and `include/metl/exp/`, the experimental tier, which may change or be
removed in a minor release ([docs/SCOPE.md](docs/SCOPE.md) section 3); hash
*values* (they may change in a minor release -- do not persist them); exact code
size; and the wording of assert messages.

Coming from 1.15.0? Read the "Upgrading" list of every 2.0.0 pre-release in
[CHANGELOG.md](CHANGELOG.md), from alpha.1 up. Each covers only its own changes.

<p align="center">
  <a href="#readme-top"><b>↑ Back to top</b></a>
</p>
