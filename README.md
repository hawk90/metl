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
  <a href="docs/PLATFORMS.md"><img src="https://img.shields.io/badge/C%2B%2B-17%20%7C%2020%20%7C%2023%20%7C%2026-00599C?style=for-the-badge&amp;logo=cplusplus&amp;logoColor=white" alt="C++17 | 20 | 23 | 26"></a>
  <a href="docs/PLATFORMS.md"><img src="https://img.shields.io/badge/Cortex--M-M0%20%7C%20M3%20%7C%20M4%20%7C%20M7-0091BD?style=for-the-badge&amp;logo=arm&amp;logoColor=white" alt="Cortex-M0 | M3 | M4 | M7"></a>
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
  <a href="#examples">Examples</a> ·
  <a href="docs/INTEGRATION.md">Integration</a> ·
  <a href="docs/SCOPE.md">Scope</a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

## Why METL?

> The standard library's building blocks, for code that must never call `malloc`.

- **No heap, no exceptions, no RTTI** — capacity is a template argument, and CI audits the symbol table of the linked image
- **"Full" is a result, not a crash** — every operation that can run out of room has a `try_` form that reports it and changes nothing
- **Safe between an ISR and the main loop** — lock-free queues, and interrupt masking that nests correctly
- **Tested on the target's instruction set** — the test suite runs under emulation on Cortex-M0, M3, M4 and M7, not only on a PC
- **Checked by default** — a broken precondition stops the program instead of corrupting memory; the level is one build setting
- **C++17, header-only** — GCC 9, Clang 11, MSVC 19.29 or newer; C++20, 23 and 26 are tested too

<br>

## Quick start

Add METL to a CMake project:

```cmake
include(FetchContent)
FetchContent_Declare(metl
  GIT_REPOSITORY https://github.com/hawk90/metl.git
  GIT_TAG        v2.0.0)
FetchContent_MakeAvailable(metl)

target_link_libraries(app PRIVATE metl::metl)
```

Hand samples from an interrupt to the main loop, with no lock and no heap:

```cpp
#include <cstdint>

#include <metl/fixed_vector.hpp>
#include <metl/spsc_queue.hpp>

metl::spsc_queue<std::uint16_t, 16> samples;  // 16 slots, inside the object
std::uint32_t dropped = 0;

void on_adc_ready(std::uint16_t raw) {        // called from the interrupt
    if (!samples.try_push(raw)) ++dropped;    // full: count it, never block
}

metl::fixed_vector<std::uint16_t, 8> next_batch() {  // called from the main loop
    metl::fixed_vector<std::uint16_t, 8> batch;
    std::uint16_t raw = 0;
    while (!batch.full() && samples.try_pop(raw)) batch.push_back(raw);
    return batch;
}
```

Zephyr, ESP-IDF, Conan, `find_package` and a single-header file:
[Integration guide](docs/INTEGRATION.md).

<br>

## Key features

### "Full" has two forms

```cpp
v.push_back(x);                          // asserts on overflow
if (!v.try_push_back(x)) { /* full */ }  // [[nodiscard]] — ignoring it warns
```

Use `try_` where the size comes from outside: a parse, a protocol frame, a burst.
Use the plain form where overflow would mean your arithmetic is wrong. The rule holds
for the whole library and a CI job checks it ([SCOPE.md §9](docs/SCOPE.md#9-the-recoverable-api-contract)).

### Errors without exceptions

```cpp
enum class cfg_error { missing, out_of_range };

metl::expected<int, cfg_error> read_gain(metl::optional<int> stored) {
    if (!stored) return metl::unexpected<cfg_error>(cfg_error::missing);
    if (*stored > 100) return metl::unexpected<cfg_error>(cfg_error::out_of_range);
    return *stored;
}

int gain = read_gain(metl::nullopt).value_or(50);
```

### A critical section you can see

```cpp
metl::guarded<metl::fixed_vector<int, 8>, metl::irq_lock> shared;

shared.with([](auto& v) {                // interrupts are masked in here
    if (!v.full()) v.push_back(42);      // the check and the push are one step
});                                      // and restored to what they were
```

Complete program: [`shared_events`](examples/shared_events.cpp).

<br>

## Modules

| Category | Types |
|:--|:--|
| **Containers** | [`fixed_vector`](include/metl/fixed_vector.hpp) [`fixed_string`](include/metl/fixed_string.hpp) [`fixed_queue`](include/metl/fixed_queue.hpp) [`fixed_stack`](include/metl/fixed_stack.hpp) [`fixed_deque`](include/metl/fixed_deque.hpp) [`fixed_priority_queue`](include/metl/fixed_priority_queue.hpp) [`ring_buffer`](include/metl/ring_buffer.hpp) [`flat_map`](include/metl/flat_map.hpp) [`flat_set`](include/metl/flat_set.hpp) [`static_unordered_map`](include/metl/static_unordered_map.hpp) [`static_unordered_set`](include/metl/static_unordered_set.hpp) [`intrusive_list`](include/metl/intrusive_list.hpp) [`intrusive_forward_list`](include/metl/intrusive_forward_list.hpp) |
| **Values and errors** | [`span`](include/metl/span.hpp) [`optional`](include/metl/optional.hpp) [`expected`](include/metl/expected.hpp) |
| **ISR and threads** | [`spsc_queue`](include/metl/spsc_queue.hpp) [`spsc_byte_ring`](include/metl/spsc_byte_ring.hpp) [`mpmc_queue`](include/metl/mpmc_queue.hpp) [`lock`](include/metl/lock.hpp) [`atomic_handle`](include/metl/atomic_handle.hpp) [`atomic_ref`](include/metl/atomic_ref.hpp) [`once_flag`](include/metl/once_flag.hpp) [`wait`](include/metl/wait.hpp) [`tick_extender`](include/metl/tick_extender.hpp) |
| **Memory** | [`object_pool`](include/metl/object_pool.hpp) [`handle_pool`](include/metl/handle_pool.hpp) [`versioned_handle`](include/metl/versioned_handle.hpp) [`arena_allocator`](include/metl/arena_allocator.hpp) [`monotonic_buffer`](include/metl/monotonic_buffer.hpp) [`intrusive_ptr`](include/metl/intrusive_ptr.hpp) |
| **Callbacks** | [`function_ref`](include/metl/function_ref.hpp) [`delegate`](include/metl/delegate.hpp) [`fixed_function`](include/metl/fixed_function.hpp) [`event_dispatcher`](include/metl/event_dispatcher.hpp) |
| **Tasks** | [`protothread`](include/metl/coro/protothread.hpp) [`stepper`](include/metl/coro/stepper.hpp) [`scheduler`](include/metl/coro/scheduler.hpp) [`deadline_scheduler`](include/metl/coro/deadline_scheduler.hpp) [`fsm`](include/metl/fsm.hpp) |
| **Hardware** | [`mmio`](include/metl/mmio.hpp) [`bitfield`](include/metl/bitfield.hpp) [`register_access`](include/metl/register_access.hpp) |
| **Text and wire** | [`format`](include/metl/format.hpp) [`parse`](include/metl/parse.hpp) [`endian`](include/metl/endian.hpp) [`crc8`](include/metl/crc8.hpp) [`crc16`](include/metl/crc16.hpp) [`crc32`](include/metl/crc32.hpp) |
| **Utility** | [`bit`](include/metl/bit.hpp) [`bitset`](include/metl/bitset.hpp) [`hash`](include/metl/hash.hpp) [`lookup_table`](include/metl/lookup_table.hpp) [`scope_exit`](include/metl/scope_exit.hpp) [`type_traits`](include/metl/type_traits.hpp) [`in_place`](include/metl/in_place.hpp) |

> **Not sure which one?** [Choosing a container](docs/CHOOSING.md) starts from what
> you want to do. [Modules](docs/MODULES.md) describes each type.

### Coming from the standard library

| Instead of | Use |
|:--|:--|
| `std::vector`, `std::string` | `fixed_vector`, `fixed_string` |
| `std::map`, `std::unordered_map` | `flat_map`, `static_unordered_map` |
| `std::function` | `fixed_function` to own it, `function_ref` or `delegate` to borrow it |
| `std::shared_ptr` | `intrusive_ptr`, or a `handle_pool` handle |
| Exceptions | `expected`, `optional` |
| `snprintf`, `strtol` | `format`, `parse` |
| `volatile uint32_t*` | `mmio`, `bitfield` |

A few types differ from `std` on purpose: see the
[contracts table](docs/COOKBOOK.md#non-standard-contracts-you-must-know).

<br>

## Examples

Each one is a complete program that checks itself, and CI builds and runs them all.

| | Example | Shows |
|:--|:--|:--|
| **Interrupts and drivers** | [`spsc_isr`](examples/spsc_isr.cpp) | `spsc_queue` (ISR pattern) |
|  | [`shared_events`](examples/shared_events.cpp) | `guarded`, `irq_lock`, `bitset` (state an ISR and the main loop both change) |
|  | [`uart_byte_ring`](examples/uart_byte_ring.cpp) | `spsc_byte_ring` (zero-copy driver region, wrap) |
|  | [`lazy_driver`](examples/lazy_driver.cpp) | `once_flag`, `try_call_once` (a driver built on first use, reached from its ISR) |
|  | [`mmio_peripheral`](examples/mmio_peripheral.cpp) | `mmio`, `register_access`, `bitfield` |
|  | [`driver_registry`](examples/driver_registry.cpp) | `intrusive_forward_list` (drivers registering across translation units) |
|  | [`assert_handler`](examples/assert_handler.cpp) | `set_assert_handler` (safe outputs, a record that survives the reset, safe mode) |
| **Tasks and timers** | [`coroutine_task`](examples/coroutine_task.cpp) | `coro/protothread` |
|  | [`deadline_tasks`](examples/deadline_tasks.cpp) | `coro/deadline_scheduler`, `fixed_priority_queue` |
|  | [`tick_extender`](examples/tick_extender.cpp) | `tick_extender`, `coro/deadline_scheduler` (deadlines across a timer wrap) |
|  | [`low_power_loop`](examples/low_power_loop.cpp) | `coro/deadline_scheduler`, `tick_extender`, `spsc_queue` (sleep until there is work, and miss none) |
|  | [`armed_timers`](examples/armed_timers.cpp) | `intrusive_list` (a timer in two lists, O(1) cancel) |
|  | [`blinky_fsm`](examples/blinky_fsm.cpp) | `fsm`, `mmio`, `delegate` |
| **Protocols and text** | [`can_frame_parser`](examples/can_frame_parser.cpp) | `bitfield`, `crc16`, `span`, `expected` |
|  | [`can_signals`](examples/can_signals.cpp) | `spsc_queue`, `bitfield` (Intel and Motorola DBC signals) |
|  | [`command_dispatch`](examples/command_dispatch.cpp) | `lookup_table`, `crc32`, `endian` (binary commands from a host) |
|  | [`wire_values`](examples/wire_values.cpp) | `parse` (telemetry fields, boundary refusal, fixed point) |
|  | [`log_line`](examples/log_line.cpp) | `format`, `fixed_string` (diagnostics without stdio) |
| **Building blocks** | [`containers`](examples/containers.cpp) | `fixed_vector`, `flat_map`, `ring_buffer` |
|  | [`allocators`](examples/allocators.cpp) | `arena_allocator`, `monotonic_buffer` |
|  | [`handles_and_pools`](examples/handles_and_pools.cpp) | `object_pool`, `handle_pool` (a stale pointer against a stale handle) |
|  | [`shared_packet`](examples/shared_packet.cpp) | `intrusive_ptr`, `object_pool` (several readers, the last one frees) |
|  | [`callbacks`](examples/callbacks.cpp) | `function_ref`, `delegate`, `fixed_function`, `event_dispatcher`, `scope_exit` |
|  | [`error_handling`](examples/error_handling.cpp) | `expected`, `optional`, `std::variant` |
| **End to end** | [`sensor_pipeline`](examples/sensor_pipeline.cpp) | `spsc_queue`→`ring_buffer`→`fixed_vector` (threaded) |

```sh
cmake -B build -S . -DMETL_BUILD_EXAMPLES=ON
cmake --build build -j
ctest --test-dir build -R metl_example --output-on-failure
```

<br>

## Platforms

| Target | What CI does |
|:--|:--|
| **Cortex-M3, M4, M7** | runs the test suite under QEMU |
| **Cortex-M0** | runs the test suite under QEMU (micro:bit); types that need compare-and-swap must not compile |
| **Zephyr** | runs the sample on `qemu_cortex_m3` |
| **ESP32, ESP32-C3** | builds the ESP-IDF sample |
| **RISC-V (rv64)** | checks that the headers compile |
| **PowerPC64, big-endian** | checks that the headers compile and runs the byte-order test |
| **Linux, macOS, Windows** | runs the test suite |

Minimum compilers, every CI job and what is not covered:
[Compilers and platforms](docs/PLATFORMS.md).

<br>

## Hardening level

`METL_HARDENING_LEVEL` decides which precondition checks are compiled in, for the
whole program: `0` (only the always-on ones), `1` (fast, the default) or `2` (debug).
How to set it in each build system: [Integration guide](docs/INTEGRATION.md#hardening-level).

<br>

## Documentation

| Page | What it answers |
|:--|:--|
| [Choosing a container](docs/CHOOSING.md) | Which type fits, and when not to use it |
| [Cookbook](docs/COOKBOOK.md) | Recipes, each backed by a compiled example |
| [Modules](docs/MODULES.md) | What each type is for |
| [When a check fails](docs/ASSERT_HANDLER.md) | What the assert handler of a product should do |
| [Integration](docs/INTEGRATION.md) | CMake, Conan, Zephyr, ESP-IDF, single header, hardening |
| [Compilers and platforms](docs/PLATFORMS.md) | Minimum versions and what CI verifies |
| [Scope](docs/SCOPE.md) | What belongs in METL; read it before opening a PR |
| [Changelog](CHANGELOG.md) | What changed, and how to upgrade |

API reference: `cmake -B build -S . && cmake --build build --target metl_docs` writes
HTML to `build/docs/html` (needs Doxygen).

<br>

## Contributing

```sh
cmake -B build -S . -DMETL_ENABLE_ASAN=ON -DMETL_ENABLE_UBSAN=ON -DMETL_WARNINGS_AS_ERRORS=ON
cmake --build build -j
ctest --test-dir build -j
```

[CONTRIBUTING.md](CONTRIBUTING.md) has the code style, the checks and the pull request
checklist. With CMake older than 3.20, run `ctest` inside the build directory.

<br>

## Status

**2.0.0** — stable ([CHANGELOG.md](CHANGELOG.md)). It is tested under QEMU, not on a
physical board ([docs/PLATFORMS.md](docs/PLATFORMS.md)). 1.x gets no further fixes
([SECURITY.md](SECURITY.md#supported-versions)).
METL follows [Semantic Versioning](https://semver.org/): the
public API changes incompatibly only in a new major version. "Public" means every
header under `include/metl/` except `detail/` and `exp/`, everything in namespace
`metl` except `metl::detail` and `metl::exp`, and the documented `METL_*`
configuration macros. Not covered: `metl::detail` and `include/metl/detail/`;
`metl::exp` and `include/metl/exp/`, the experimental tier, which may change or be
removed in a minor release ([docs/SCOPE.md](docs/SCOPE.md) section 3); hash
*values* (they may change in a minor release -- do not persist them); exact code
size; and the wording of assert messages.

Coming from 1.15.0? Read "Upgrading from 1.15.0" under 2.0.0 in
[CHANGELOG.md](CHANGELOG.md).

<br>

## License

Apache License 2.0 — see [LICENSE](LICENSE).

<p align="center">
  <a href="#readme-top"><b>↑ Back to top</b></a>
</p>
