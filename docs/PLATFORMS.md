# Compilers and platforms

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
[`ci.yml`](../.github/workflows/ci.yml)).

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
- Xtensa: an ESP-IDF build for the ESP32, which does not run
- PowerPC64, big-endian: the headers compile, and the endian test runs
- Hosts, for development and testing: x86-64 Linux and Windows, AArch64
  macOS. Each is supported; see [Host platforms](SCOPE.md#host-platforms).

Cortex-A is not a tested target: CI only assembles `wait.hpp` for a Cortex-A7 (`arm-hints`).

## Platform support matrix

What CI actually exercises versus what is supported-but-not-automatically-verified.
"CI-verified" means a job in [`.github/workflows/ci.yml`](../.github/workflows/ci.yml)
builds (and, where noted, runs) METL on that platform on every pull request that
changes more than Markdown, and nightly on `main`. A failed nightly run opens an issue.

**No release is tested on a physical board.** Target tests run under QEMU, with real
interrupts: `tests/control/firmware_irq_test.cpp` is a small firmware with nested
interrupts, a queue that overflows, deadlines, `WFI` sleep and a reset by the assert
handler. The tests in `tests/scenarios/` are small versions of real products, each with
the trouble such a product meets. QEMU does not model caches, DMA, bus timing, power or
the order in which another core sees memory, so check those on your hardware.

### CI-verified

| Area | Platform / config | What CI does | Job |
| --- | --- | --- | --- |
| Host | Linux × gcc / clang and macOS × clang, each × Debug / Release / MinSizeRel; Windows × MSVC × Debug / Release, `/WX`, with the examples | build + `ctest` | `host-test` |
| Host hardening | Release **+ `-Werror`** (clang **and gcc**) | build + `ctest` (NDEBUG warning gate) | `release-werror` |
| Host LTO | Release + IPO/LTO | build + `ctest` | `lto` |
| Sanitizers | Linux / clang — ASan+UBSan (Debug; again at `METL_HARDENING=0`; again optimized), TSan (Debug, `-Werror`) | build + `ctest` (incl. threaded tests) | `sanitizers` |
| ARM Cortex-M (gcc) | Cortex-M0/M3/M4/M7, freestanding | cross-compile + code size | `arm-cross` |
| **ARM Cortex-M (run)** | **Cortex-M3 / M4 / M7 under qemu-system-arm** (mps2-an385 / an386 / an500) | **cross-compile + RUN the test suite and the examples** — every one except the deny-list in [`tools/target/run_qemu_tests.py`](../tools/target/run_qemu_tests.py), each entry with its reason (threads, exceptions, host runtime) | `qemu-conformance` |
| **ARM Cortex-M0 (run)** | **a real Cortex-M0 under qemu-system-arm** (micro:bit, 16 KB of RAM) | runs the same tests and examples, except that the test files that need a compare-and-swap (`mpmc_queue`, `atomic_handle`, the atomic `intrusive_ptr` counter, `atomic_ref`'s read-modify-write) must *fail to compile*. The few tests that need more RAM (`TOO_LARGE_FOR_MICROBIT` in the runner) run as an ARMv6-M build on the AN385 | `qemu-conformance` |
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
| Coverage | host, Clang source-based | `include/metl` line + branch coverage against a floor, and MC/DC reported without one; the line and branch report is shown on [Codecov](https://codecov.io/gh/hawk90/metl), display only. Every missed or partial line is either tested or listed with its reason in `tools/host/coverage_records.txt` (such as code evaluated only at compile time, or an unreachable defensive branch); an unlisted one fails | `coverage` |
| Benchmarks | host | build + run each suite (`--quick`); instructions executed per benchmark, counted under cachegrind, against a budget (`tools/target/check_instructions.py`); wall-clock numbers are informational only | `bench-smoke` |
| Code size and RAM | Cortex-M0/M3/M4/M7, `-Os` | code, constants, static RAM including TLS and deepest stack frame of the probes against per-target budgets (`tools/target/check_size.py`, `tools/target/check_stack.py`); under QEMU, the runtime stack high-water mark without and with LTO and guest instructions per benchmark region (`tools/target/check_qemu_probes.py`); each release attaches the measurements as `metl-X.Y.Z-measurements.json` | `invariants` |
| Header hygiene | per-header self-containment + umbrella completeness | `-fsyntax-only` per header + `ctest` | `header-checks` |
| API contract | every public header | every `try_*` is `[[nodiscard]]` and `try_` is reserved for recoverable forms; a self-test canary must still fail; a single-pass iterator must **not** compile | `api-contract` |
| Source compatibility | host | the previous release's tests and examples build against this tree's headers | `source-compat` |
| Mixed compilers | GCC and Clang, each way | `intrusive_ptr` crosses a library boundary between the two; link + **run** | `mixed-abi` |
| Hint and fence instructions | ARM; the fences also on AArch64 and RISC-V | the object code has each hint of `wait.hpp` where the core has it, and the expected fences of `register_access.hpp` | `arm-hints` |
| Install / consume | `find_package(metl)` downstream | install + build + **run** a consumer | `install-check` |
| Conan package | `conan create` + `test_package/` | build + **run** a consumer against the *packaged* headers; a pre-C++17 profile must be refused | `conan` |
| Single-header | generated amalgamation of every stable public header | redirect every `metl/*.hpp` at it and **run the whole test suite through it** | `amalgamation` |
| Static analysis | clang-tidy, deduplicated | every finding must be listed in `tools/host/clang_tidy_baseline.txt`, and a listed finding that is gone must be removed | `clang-tidy` |
| Consumer warnings | clang and gcc × C++17 / C++20 | every host test, fuzz and example TU under a strict consumer warning set, as errors | `consumer-warnings` |
| Fuzzing | libFuzzer + ASan/UBSan, every `fuzz/` harness | bounded run of each harness; fails on crash, leak or timeout | `fuzz-smoke` |
| Mutation testing | host | deliberately broken library builds; every mutant must be caught by some gate (`tools/host/check_mutants.py`) | `mutants` |
| Security scan | CodeQL `security-and-quality` | analyse a build that **instantiates the templates**, weekly + per PR | `analyze / c-cpp` ([`codeql.yml`](../.github/workflows/codeql.yml)) |
| Examples | every `examples/*.cpp`, with any further translation units of it in `examples/<name>/`, `-Wall -Wextra -Werror` | build + **run** (self-checking); they also run on the four Cortex-M cores above | `examples`, `qemu-conformance` |

Cross-cutting frontends covered by the above: **GCC**, **Clang**, and **MSVC** on
host; **arm-none-eabi-gcc** and **clang** (bare-metal ARM); **RISC-V** (rv64 and
ESP32-C3); **Xtensa** (ESP32); **PowerPC64** big-endian. Build types: Debug,
Release, MinSizeRel (`-Os`), plus LTO. Runtime configs: no-exceptions, no-RTTI,
freestanding, newlib-nano and picolibc libcs.

The distinction worth drawing out: most embedded C++ libraries are *cross-compiled*
in CI. METL's test suite is **executed** under emulation — every test not on a short,
reasoned deny-list, on each of Cortex-M0, M3, M4 and M7 — so container, queue, allocator and vocabulary behaviour is verified on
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
