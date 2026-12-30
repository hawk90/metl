# METL Scope

What belongs in METL, what does not, and how a contributor can tell the
difference without asking.

The axis is **not** "does it work on an MCU?" — that question blocks useful
techniques for the wrong reason and is hard to review. The axis is
**invariants**. Keep all five and the topic is in scope, whatever it is. Break
one and it is out of scope, however embedded it sounds.

---

## 1. The five invariants

| # | Invariant | Enforced by |
|---|---|---|
| I1 | **No heap.** No `malloc`/`free`/`operator new`/`sbrk` reachable from any public API. | `invariants` CI job (symbol audit) |
| I2 | **No exceptions, no RTTI.** The library originates no exception: no `throw` of its own, no `dynamic_cast`, no `typeid`. In a build with exceptions on, a user's `T` may still throw; the containers then clean up and rethrow it with `throw;`, so the user's exception propagates and the container stays valid, though not always unchanged (each header says what it holds). Those rethrow paths are compiled out under `-fno-exceptions`. | `invariants` CI job + `-fno-exceptions -fno-rtti` builds; the rethrow paths by `host-test` (exceptions on: `throwing_element`, `conformance_throwing`, `arena_throwing_ctor`) |
| I3 | **Deterministic.** Every public operation has a bounded worst-case execution time — no unbounded loops on data, no unbounded retry, no allocation-shaped latency cliffs. | Review, plus `api-contract` CI job (`check_progress_guarantee.py`) for the *stated* guarantee |
| — | *(not an invariant, but the same discipline)* **Claims about hardware behaviour are verified by executing the target's code, under emulation.** `qemu-conformance` runs the test suite on emulated Cortex-M0, M3, M4 and M7 cores; `irq_lock` is checked against a real SysTick interrupt rather than by reading its own register back. | `qemu-conformance` CI job |
| I4 | **Header-only, C++17.** No separately compiled TU required. Every header compiles as C++17; anything from a later standard is behind a feature test and leaves the C++17 build as it is. | `host-test`, `cross-syntax` |
| I5 | **Self-contained headers.** Every public header compiles standalone; every public header is reachable from the umbrella (or is explicitly opt-in — see §3, Tier 2). | `header-checks` CI job |

Four of the five are machine-checked. I3 is the one that needs a human to decide
*what* the bound is, which is why it gets its own vocabulary below.

What a machine can check is whether a human decided at all, and
`tools/source/check_progress_guarantee.py` does: every public header must state a
guarantee, in this vocabulary, in its doc comment. The script has an `EXEMPT`
list for headers with no runtime operation to bound — macros, tag types,
compile-time traits — and every entry carries its reason.

### I3 in detail — what "deterministic" means here

"Deterministic" is a narrow claim, not a vibe. A public operation must state
which of these it provides:

| Guarantee | Meaning | Acceptable where |
|---|---|---|
| **wait-free, bounded** | Completes in a fixed number of steps known at compile time. | Anywhere, including ISR context |
| **lock-free** | System-wide progress; an individual thread may retry. Retry count is *not* bounded. | Multi-core only; never ISR↔main on a single core |
| **blocking, bounded** | Blocks, but the critical section is bounded and interrupt-safe. | With `irq_lock` on single-core |
| **blocking, unbounded** | — | **Not acceptable in METL.** |

Complexity alone is not a progress guarantee. `O(1) amortized` with a rehash
cliff is not deterministic; `O(n)` with a compile-time-known `n` is.

**Bounded by the caller.** Some operations walk something the caller supplies,
so their `n` is not known at compile time:
- a NUL-terminated string, for the `const char*` overloads of the
  `fixed_string` functions (the CRC and `hash` refuse a `char*`);
- an input span, for `parse.hpp`;
- a round limit, for `coro::scheduler::run_until_idle` (`max_rounds`);
- the elements the caller has linked, for `clear` on the intrusive lists and
  `erase(t)` on the forward one.

Such an operation is still bounded: it takes no step the caller's input does
not account for, and never retries or waits. Its header states it as
"bounded by the caller" (or names the bound, "bounded by the input span") and
says what `n` counts. The caller who needs it inside a fixed budget, an ISR
for one, owns that bound: it keeps the string, the span, the round limit or
the number of linked elements within the budget.

---

## 2. Permanent rejections

These are settled. A PR proposing one gets closed with a link to this section,
not a debate.

| Rejected | Invariant broken |
|---|---|
| Any container with a heap fallback (`small_vector` that spills to `new`, etc.) | I1 |
| Exceptions the library throws itself, or RTTI, in any form, including "opt-in" builds (a user's exception is propagated, see I2) | I2 |
| Unbounded retry loops, unbounded backoff, unbounded spinning | I3 |
| Separately compiled library component (`.cpp` that must be built and linked) | I4 |
| Anything requiring an OS (futex, pthreads, `std::thread`, filesystem) in the core | I4/I1 |

"It sounds embedded" is not an argument. A heap-fallback `small_vector` is the
canonical example: it is marketed at embedded users and is still a permanent no.

---

## 3. Tiers

A tier is a set of targets a feature is claimed to work on. Tiers are cheap to
declare and expensive to keep honest, so:

> **Rule: a tier and its CI job arrive in the same PR. No job, no tier.**

This is the whole governance model. It is not a maintainer veto — it is a
mechanical condition anyone can satisfy. GitHub provides free ARM64 runners, and
`qemu-user` execution tests attach exactly the way the existing `big-endian /
powerpc64` job does. The barrier is lower than it looks.

### Tier 0 — Core

Supports every target in the CI matrix: Cortex-M0/M3/M4/M7, ESP32 (Xtensa), RV32/RV64,
PPC64 BE, x86-64, AArch64 (host). No capability requirements beyond C++17. CI runs the
tests on some of these and only compiles for others: see [PLATFORMS.md](PLATFORMS.md).

Everything in `metl/` reachable from `metl/metl.hpp` and not capability-gated is
Tier 0 — the umbrella also includes the Tier 1 types below (`atomic_handle`,
`mpmc_queue`), which refuse to compile where the capability is missing. New Tier 0 code
needs no new CI job — the existing matrix already covers it.

### Tier 1 — Capability-gated

Requires a hardware capability that not every Tier 0 target has. Must be gated
by a trait/`static_assert`, must have a documented fallback or a clean compile
error, and must bring its own CI job.

Examples and their gates:

| Feature | Requires | Fallback |
|---|---|---|
| `atomic_handle` | lock-free single-word CAS (ARMv7-M+) | **none** — `static_assert` fires; mask interrupts instead. Job: `handle-atomics` |
| bounded MPMC queue | CAS (ARMv7-M+, RV32A) | `guarded<fixed_queue, irq_lock>` on Cortex-M0 |
| ~~`atomic<bitfield<...>>`~~ | — | **Not planned** as a distinct type; compose `std::atomic<Carrier>` with `bitfield` — see §5 |
| ~~double-width CAS free-list~~ | — | **Not planned** — superseded by `versioned_handle`; see §5 |
| ~~bounded hazard domain~~ | — | **Not planned** — no caller; see §5 |
| SIMD (NEON/SSE) accelerated CRC, `flat_map` probe | compile-time ISA selection only | scalar path |

Runtime ISA dispatch is **not** allowed — it breaks I3 (branchy, unbounded in
the worst case) and bloats the image for the targets that matter.

### Tier 2 — Experimental

Lives under `metl::exp::` / `metl/exp/`, is **not** included by the umbrella
header, and carries an explicit "experimental: may change or be removed in a
minor release" notice. The 1.0 Semantic Versioning promise does not cover it.

Because `header-checks` verifies umbrella completeness and per-header
self-containment *separately*, an opt-in header that a user must name
explicitly (`#include <metl/exp/...>`) does not violate the
"host and embedded parity" principle in CONTRIBUTING.md: the user opted out of parity
themselves. This is the extension space, and it already exists in the CI
structure — no policy change needed to use it.

An experimental type has a tracking issue that states, before the type lands,
when it is promoted to Tier 0 or 1 and when it is removed. Removing one needs no
deprecation cycle, only a CHANGELOG entry that gives the reason.

The tier is empty.

What is checked, so the rules above do not rest on review:

- `tools/source/check_tiers.py`: every header under `include/metl/exp/` carries the
  notice above and names its tracking issue, declares into `metl::exp`, and no
  header outside `exp/` opens that namespace or includes an `exp/` header. A
  core type that wants an experiment's implementation includes it from
  `detail/`, as the Tier 2 bitset kept its own in `detail/bitset.hpp`.
- `cmake/CheckUmbrella.cmake`: the umbrella header includes every public header
  except those under `exp/`, and fails if it includes one of them.
- `header-checks` builds each `exp/` header on its own, like any other.
- `tools/source/check_conformance.py` gives `exp/` headers no blanket exemption: one that
  holds user objects is registered in the property suite like any other.
- The single header built for each release comes from the umbrella, so it holds
  no Tier 2 type, and `tools/host/check_amalgamation.py` leaves out the tests of
  `exp/` headers and lists them.

`CODEOWNERS` may delegate an experimental area to the contributor who brought
it.

### Host platforms

METL targets embedded devices, but its tests, examples and benchmarks also
build and run on a developer's machine, and three hosts are supported for that
(#462). Supported means a change that breaks the build or a test on one of them
is a bug, and CI builds and tests on each one, because each checks something
the others do not:

| Host | What only this host checks | Job |
|---|---|---|
| Linux x86-64 | GCC and Clang with libstdc++, and every job not named below | most jobs |
| macOS AArch64 | Apple clang; the test suite with libc++; the lock-free tests on a host CPU with a weak memory model | `host-test / macos-26` |
| Windows x86-64 | MSVC with `/WX` in Debug and Release, with the examples; MSVC 19.29, the README's floor | `host-test / windows-2025`, `compiler-floors / msvc-19.29` |

The maintainer tools under `tools/` are a different matter: CI runs them on
Linux, and `tools/pre_push.py` on macOS. Nothing runs them on Windows.

---

## 4. PR checklist

Copy into the PR description:

```
- [ ] I1  no heap: `invariants` job green (no malloc/new/sbrk in the image)
- [ ] I2  no exceptions/RTTI: `invariants` job green
- [ ] I3  progress guarantee stated in the header doc comment
          (wait-free bounded / lock-free / blocking bounded) — the
          `api-contract` job checks that one is stated; you decide what it is
- [ ] I4  header-only, C++17, self-contained
- [ ] I5  new header added to the umbrella, or explicitly Tier 2 opt-in
- [ ] new public type exercised in tests/embedded/invariant_api_probe.cpp
      (the gate only proves what the probes link; `check_probe_coverage.py` fails otherwise)
- [ ] new public header has a block in tests/embedded/type_size_probe.cpp
      (`check_type_sizes.py` fails otherwise)
- [ ] tier declared (0/1/2); if 1 or 2, the CI job is in THIS PR
- [ ] single-core ISR safety: lock policy documented or `irq_lock` default
- [ ] R1 (§9): every capacity-failing operation has BOTH an asserting form and a
      `try_` form — `api-contract` checks R2/R3 mechanically but not this
- [ ] Tier 2: the tracking issue states the promotion and removal criteria
- [ ] a type turned down or deferred in §5 records how that was checked (what
      was searched, which cases were weighed), so the premise can be checked again
```

---

## 5. What gets in, and what does not

### The caller rule

A public type nobody uses costs an API-stability promise and returns nothing. So a
new type needs a caller inside the library: `coro::deadline_scheduler` uses
`fixed_priority_queue`, and `object_pool` uses `bitset`.

A **leaf utility for the application boundary** — `spsc_byte_ring` for a driver's
DMA region, `format.hpp` for a log line — cannot have one, because what calls it is
by definition outside METL. Its PR answers two questions instead:

1. **Is the gap structural or speculative?** `ring_buffer` can show the elements it
   holds as contiguous memory (`as_spans()`), but not its free space, so no other
   type *can* hand a peripheral a region to fill. That is structural. "It would be
   nice to have" is not.
2. **Is it exercised by a real use?** The PR ships an example that does the actual
   job, checks itself and reaches the hard case: `uart_byte_ring.cpp` crosses the
   ring's seam, and fails if it ever stops doing so.

### Waiting for a use

| Item | What it needs |
|---|---|
| compile-time SIMD (CRC, the `flat_map` probe) | A workload. It takes a capability gate, ISA-specific code and a CI job, and would help only large buffers on hosts; the nibble table already made the CRCs 1.7x faster without any of them. |
| compile-time string map | A caller inside the library. |
| `handle_pool::handle_of(const T*)`, the handle of a live object from its address | A driver whose completion path holds only an address. An address carries no generation, so for a reused slot it would return the new object's handle; storing the handle in the object has no such gap (#501). |
| `bitset` parity with `std` (`flip`, `~`, `&=`, `operator[]`) and `N == 0` | A caller. Adding them later breaks no code. |

### Not planned

| Item | Why not |
|---|---|
| double-width CAS free-list | Superseded by `versioned_handle` before it was ever built. §7 argues the handle is strictly better *for this job*: a full-width counter instead of the bits a pointer can spare, a plain 32-bit CAS instead of `cmpxchg16b`/`CASP`, and no assumption about pointer representation. Building it now would be building the thing that argument says is unnecessary. |
| bounded hazard domain | Hazard pointers solve "dereference a pointer another thread may free". METL avoids that shape by design — `handle_pool` re-validates a generation on every access instead, so a stale handle resolves to `nullptr` rather than to freed memory. No caller inside the library. Reopen if a pointer-based lock-free structure is ever added. |
| `atomic<bitfield<...>>` as a distinct type | `bitfield.hpp` already packs; `std::atomic<Carrier>` already sequences. What is left is a CAS retry loop, which `atomic_handle` already demonstrates for a packed word. A new public type for that is API-stability commitment bought with roughly fifteen lines of composition. Reopen if a caller needs single-field atomic update badly enough to justify the Tier 1 job that would come with it. |
| `tagged_ptr<T, Bits>` | Alignment-derived tagging is portable and harmless, but it no longer has a job here: the free-list ABA problem that motivated it is solved better by `versioned_handle` (§7), and "a small tag beside a pointer" is already covered by `std::variant` and `bitfield`. Adding a public type with no user inside the library buys an API-stability commitment and nothing else. Reopen if a concrete caller appears. |
| `spin_lock` | See §6. |
| upper-bit `packed_sync_ptr` | AArch64 PAC signs the top bits, MTE claims 56–59, x86-64 LA57 leaves 7, Intel LAM / AMD UAI give the top bits hardware semantics, and HWASAN uses the top byte. Folly can do this because Meta controls the fleet; a library that does not know its deployment target cannot. The real supported set collapses to "x86-64/AArch64 with no PAC, no MTE, no HWASAN, and LA48" — not worth a tier. Build-time opt-in at best. |
| OS-assisted tier (futex etc.) | It breaks freestanding and adds little for METL's users. |

Heap fallbacks, exceptions and RTTI are in [§2](#2-permanent-rejections).

---

## 6. Why `guarded<T, Lock>`, not a lock policy on every container

**A container that locks each operation cannot make a compound operation
atomic.** `if (!q.full()) q.push(x)` is still a race when both calls lock
individually. Per-operation locking therefore buys the *appearance* of thread
safety, at the price of a hidden cost in every call and a doubled API surface on
every container. It is why the standard library, Abseil and Folly all leave
containers unsynchronised and offer a wrapper (`folly::Synchronized`) instead.

`guarded<T, Lock>` is that wrapper: it owns the value and hands it out only
inside a critical section, so one lock can span exactly as many operations as the
invariant requires. It has no `get()` — an escape hatch would make it decorative.

`irq_lock` masks interrupts by **saving and restoring PRIMASK**, never by
blanket-enabling: an `unlock()` that simply enabled interrupts would re-enable
them inside a caller's own critical section that had deliberately disabled them.
The state travels with the guard rather than the lock, so sections nest and the
policy costs zero bytes.

**No `spin_lock`.** On a single-core target a spinlock between an ISR and the
main loop always deadlocks, and single- versus multi-core is not detectable at
compile time — so unlike every other capability here, misuse could not be turned
into a compile error. A primitive whose misuse is both easy and silent is not
worth the convenience.

---

## 7. Why handles, not tagged pointers

Worth writing down because it is the template for translating a technique
rather than importing it.

The observation Folly starts from is "a pointer word has unused bits." The
translation into METL's constraints is not "let's use the unused bits" — it is:
METL is *fixed-capacity*, so **there is no reason to store a pointer at all**.

```cpp
struct pool_handle {          // 4 bytes
    std::uint16_t index;      // slot in a pool of N <= 65535
    std::uint16_t generation; // ABA + use-after-free detection
};
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
```

Against the alternatives:

| Approach | ABA bits | Portability |
|---|---|---|
| alignment tagging | 3 (`alignof(Node) == 8`) | portable, but 3 bits is not an ABA counter |
| upper-bit packing | ~16 | breaks under PAC/MTE/LA57; 64-bit only |
| **handle** | **16** (15 in `handle_pool`, which issues odd generations only) | **zero assumptions about pointer representation** |

What falls out:

- 32-bit CAS suffices → works on Cortex-M3/M4/M7 and RV32 as-is (M0 uses `irq_lock` regardless).
- Immune to PAC, MTE, LAM, HWASAN — it never touches a pointer.
- Generation mismatch catches use-after-free: a stale handle resolves to `nullptr`, which is what a weak reference is for.
- Half the size → better false-sharing and cache-footprint behaviour.

So `atomic_handle` lands in **Tier 1** and does the job `atomic_tagged_ptr`
was proposed for, better. Splitting a tier is what you do when the translation
fails; this is what it looks like when it succeeds.

---

## 8. The gates

Every machine-checked claim in this repository is one of these. The table is
enforced: `tools/source/check_docs.py` rule **D6** fails the build if a
`check_*.py` under `tools/` is missing from it, or if it names one that does not exist.

| Gate | What it measures | Proves it still bites |
|---|---|---|
| [`check_invariants.py`](../tools/target/check_invariants.py) | I1/I2: no `malloc`, no throw path, no RTTI, in a linked ARM image | a canary TU that must FAIL the audit, **and** `--self-test` — the canary is built `-fno-exceptions -fno-rtti` alongside the probe, so it can only violate `heap`; the self-test is what proves the other two categories still bite |
| [`check_size.py`](../tools/target/check_size.py) | code, constants, and static RAM including TLS against per-target budgets, with sections classified by ELF type and flags rather than name; writes the measurement record each release attaches | `--self-test` |
| [`check_type_sizes.py`](../tools/target/check_type_sizes.py) | flash of each public type compiled alone, for Cortex-M0 and M3, exactly as recorded in `type_sizes.txt`; a public header without a block fails | `--self-test` |
| [`check_stack.py`](../tools/target/check_stack.py) | deepest stack frame; rejects any `dynamic` frame outright | `--self-test` |
| [`check_instructions.py`](../tools/target/check_instructions.py) | instructions executed per benchmark, via cachegrind | `--self-test` |
| [`check_qemu_probes.py`](../tools/target/check_qemu_probes.py) | under QEMU: the runtime stack high-water mark without and with LTO, and guest instructions per benchmark region on each Cortex-M; a missing, saturated or unparseable measurement fails, and a canary must raise the mark | `--self-test` |
| [`check_api_contract.py`](../tools/source/check_api_contract.py) | §9 R2/R3/R4/R6 across every public header | `--self-test` |
| [`check_barriers.py`](../tools/target/check_barriers.py) | `barrier_full()`, `barrier_acquire()` and `barrier_release()` emit the fences that order device accesses, on Cortex-M, Cortex-A, AArch64 and RISC-V | `--self-test` |
| [`check_abi_tag.py`](../tools/host/check_abi_tag.py) | a library and an application built with a different `METL_HARDENING` or exception setting fail to link when a function between them takes a METL type; one that only returns it, or takes it inside another struct, still links (#796); the same settings link; two TUs at different levels that use METL only internally keep their own checks in either link order (#344) | `--self-test` |
| [`check_project_level.py`](../tools/host/check_project_level.py) | one `METL_HARDENING_LEVEL` reaches every CMake target, from a subdirectory or an installed package, and a target that asks for another level does not compile | `--self-test` |
| [`check_layout.py`](../tools/source/check_layout.py) | no type's `sizeof`, `alignof` or named member offset changed since the last release, in a minor or patch release, unless listed | `--self-test` |
| [`check_probe_coverage.py`](../tools/source/check_probe_coverage.py) | every public header is in the I1/I2 probes and in a scenario of `tests/scenarios/`, or listed with a reason | `--self-test` |
| [`check_progress_guarantee.py`](../tools/source/check_progress_guarantee.py) | I3: every public header states a progress guarantee | `--self-test` |
| [`check_conformance.py`](../tools/source/check_conformance.py) | that every type holding user objects runs the property suite in `tests/conformance/`, so a bug class fixed in one type is checked in all | `--self-test` |
| [`check_erase_if_registered.py`](../tools/source/check_erase_if_registered.py) | that every type with an `erase_if` runs the shared `erase_if` properties in `tests/conformance/` | `--self-test` |
| [`check_assert_trips.py`](../tools/host/check_assert_trips.py) | that a test trips every `METL_ASSERT` precondition, as a per-header ratchet that may only fall, so a check that no test trips cannot be deleted or inverted unnoticed (#364) | `--self-test` |
| [`check_source_rules.py`](../tools/source/check_source_rules.py) | S1: placement new is `::new`; S2: a check shaped like a memory-safety guard is `METL_HARDEN` or carries its reason; S3: no `constexpr` function that can never be constant-evaluated | `--self-test` |
| [`check_antipatterns.py`](../tools/source/check_antipatterns.py) | the anti-patterns in [`antipatterns.yaml`](../tools/source/antipatterns.yaml), each with the bug that taught it: a regex for those text can show, with reasoned exceptions that may not go stale, and for the rest the CI job or test that catches it, which must still exist | `--self-test`, plus each regex's `bad` and `good` examples |
| [`check_tiers.py`](../tools/source/check_tiers.py) | T1–T4: every Tier 2 header under `exp/` carries the experimental notice and names its tracking issue, declares into `metl::exp`, and no other header includes one; `cmake/CheckUmbrella.cmake` keeps them out of the umbrella | `--self-test` |
| [`check_amalgamation.py`](../tools/host/check_amalgamation.py) | the shipped single header builds and runs the whole suite | `--self-test` |
| [`check_docs.py`](../tools/source/check_docs.py) | D1–D8: the documentation claims a machine can settle | `--self-test` |
| [`check_compile_fail.py`](../tools/host/check_compile_fail.py) | that the public `static_assert`s actually fire, and that the gap between how many there are and how many are pinned only shrinks | `--self-test` |
| [`check_source_compat.py`](../tools/host/check_source_compat.py) | source compatibility across a minor or patch release: the previous release's tests and examples build and pass against the current headers, and an old test that may break is recorded with its issue (#343) | `--self-test` |
| [`check_mutants.py`](../tools/host/check_mutants.py) | that the gates above notice a deliberately broken library | `--self-test` |
| [`check_changelog.py`](../tools/repo/check_changelog.py) | C1–C3: that every change to code under `include/` carries a well-formed fragment in `changelog.d/`, and that nobody writes into the shared `[Unreleased]` list the fragments replace (#272) | `--self-test` |
| [`check_commit_message.py`](../tools/repo/check_commit_message.py) | that a pull-request title -- the subject squash-merging puts on main -- follows Conventional Commits with the agreed types | `--self-test` |
| [`check_provenance.py`](../tools/repo/check_provenance.py) | that a commit on `main` is released only when every `ci.yml` job passed on its exact tree: on the pull request that put the tree there (same repository, the tested tree recorded by `ci-gate`, a documentation-only change chained to a parent that passed), or else in full on the push (#431); and `main-gate`'s verdict over `main.yml` | `--self-test` |
| [`check_ci_gate.py`](../tools/repo/check_ci_gate.py) | G1–G11. G1–G8: that every gate above can actually stop a merge — each `ci.yml` job is inside the `ci-gate` fan-in, whose verdict is run against synthetic results and must fail on a failed, skipped or cancelled job, and each context in `.github/required-checks.txt` still reports on a pull request — and that `main.yml`'s `main-gate`, which the release gate reads, fans in every `main.yml` job; G9: that every `cmake --build` in a workflow or a tool CI runs names a job count, since a bare `-j` started 118 compiles on a 4-core runner and got CodeQL's runner shut down on main; G10: that every `pip install` in a workflow passes `--require-hashes`, which Scorecard otherwise reports only after the merge; G11: that every job running apt or ccache-action first checks the runner's Ubuntu apt source (`.github/actions/apt-sources`), which some runner images ship empty | `--self-test` |

`check_ci_gate.py` is last for a reason: it is the gate on the gates. The
required contexts are listed in `.github/required-checks.txt`, and `ci-gate` is
the only one of them from `ci.yml`. The only way `ci-gate` stops meaning "every `ci.yml`
job passed" is a job left out of its `needs:`, which is what G1 refuses. The two
sharp edges are written down in the checker: a matrix-derived name cannot be
required (editing the matrix would leave the branch pending forever), and a
*skipped* required check counts as **passing**, which is why G3 insists on
`if: always()` and G5 refuses to require anything that skips on a pull request.

Not in the table because they are not `check_*.py` gates: `metl_header_odr_link`
(two TUs that each include every public header, linked into one program), the `sizeof` ratchet
(`tests/core/ram_footprint_test.cpp`), the comparison-count bound
(`tests/containers/operation_count_test.cpp`), the coverage floor and the
missed-line records (`tools/host/coverage.py`, `tools/host/coverage_records.txt`), the clang-tidy finding baseline
(`tools/host/clang_tidy_report.py`, `tools/host/clang_tidy_baseline.txt`), and the
consumer-warning matrix in `ci.yml`.

### How the invariant gate works

`tools/target/check_invariants.py` reads the **symbol table of a fully linked image**
(`nm`) and fails if forbidden symbols are present. It does not run the binary.

Two design notes worth preserving:

**Why symbol audit, not linker poisoning.** The classic trick — define
`operator new` so it references an undefined symbol — depends on `--gc-sections`
behaviour and gives different answers under GNU ld, lld, and IAR. Reading the
final symbol table is linker-agnostic, produces a readable error, and proves
I1 and both halves of I2 (exceptions and RTTI) in one pass.

**Why the probe cannot be an existing example.** A single `printf` sinks the
gate: newlib's `vfprintf` uses `malloc` for internal buffering. The probe must
be stdio-free and accumulate its results into a `volatile` sink returned from
`main()`. (picolibc's tinystdio does not allocate, so this trap only springs on
newlib — but the probe must pass under both.)

**The probe supplies its own `abort()`, and the reason is a real finding.**
`METL_ASSERT` / `METL_HARDEN` bottom out in `std::abort()` unconditionally —
even a custom handler is followed by `abort()` so the path is provably
`[[noreturn]]` (see `assert.hpp`). newlib's `abort()` calls `raise()`, and
newlib's signal machinery allocates its handler table with `_malloc_r`. So **on
newlib, any image containing a METL assert transitively links `malloc` and
`_sbrk`** — which is what the first run of this gate found. The probe's own
object file references nothing but `abort`, so this is a property of newlib, not
of METL, and supplying `abort()` is what a bare-metal user does anyway alongside
`_exit` and the other stubs. Users on newlib who need a provably heap-free image
must do the same.

**The gate proves what the probes link, and nothing more.** `invariant_probe.cpp`
is also the size ratchet's fixed workload, so the rest of the public API is in
`invariant_api_probe.cpp`, which has no size budget. `embedded_smoke.cpp` is not
linked: its namespace-scope objects register destructors through `__cxa_atexit`,
which newlib can route to `_malloc_r`; see the comment at the top of
`tests/embedded/invariant_probe.cpp`. `tools/source/check_probe_coverage.py` fails when a
public header is neither used by a probe nor listed with a reason. It checks that a
header is included and one of its names is used, not that every member function
is instantiated. A probe that does not call a function proves nothing about it.

**A canary is mandatory.** `tests/embedded/invariant_canary.cpp` deliberately
links `operator new`, and the `invariants` job's "Canary must FAIL the audit"
step fails the build if the audit passes it; `check_invariants.py --self-test`
covers the categories the canary cannot reach. A gate that
cannot fail is not a gate; if the canary starts passing, the audit logic is
dead.

**Semihosting is not needed, and must not be used.** The gate links but never
executes, so no QEMU and no semihosting. That is a feature: a new target gets
the gate with a cross toolchain alone, no emulator. And `--specs=rdimon.specs`
would actively poison it — its crt0 sets up the heap via the `SYS_HEAPINFO`
semihosting call, and that startup object is linked unconditionally, so heap
symbols enter the image with nothing to do with METL. `nosys.specs` is fine:
libnosys is an archive, so `_sbrk` is only pulled in if something references it
— meaning **`_sbrk` appearing under nosys is a true positive and must never be
allowlisted**. `check_invariants.py` refuses `--allow _sbrk` outright rather than
leaving that rule in prose, where it would erode.

| specs | Gate |
|---|---|
| `-nostdlib -nostartfiles` | cleanest |
| `--specs=nosys.specs` | OK — `_sbrk` here is a real violation |
| `--specs=rdimon.specs` | ✗ semihosted startup drags in heap setup |

The existing `picolibc-qemu` job stays as-is: it proves the code *runs*, the
gate proves certain symbols *are absent*. Different axes, complementary.

A runtime trap (override `_sbrk` to `abort()` and run under QEMU) is
deliberately not used: it only covers paths the test actually executed, whereas
the static audit covers everything linked into the image.

---

## 9. The recoverable-API contract

A fixed-capacity library lives or dies on one question: **when an operation does
not fit, is that a bug or a normal Tuesday?** Both answers are legitimate, and
they need different APIs. METL provides both, and this section is what "both"
means precisely.

### R1 — the pair

Any operation that can fail because the container is **full** has exactly two
forms:

| Form | On failure |
|---|---|
| `X(...)` | Treats it as a precondition violation: asserts and aborts. |
| `try_X(...)` | Reports it by return value and leaves the container **unchanged**. |

`spsc_queue` and `mpmc_queue` have only the `try_` form: whether they are full
depends on another context, so it is never a caller's bug.

One `try_` form does not keep the "unchanged" half:
`mpmc_queue::try_emplace` with exceptions enabled and a `T`
constructor that can throw: it builds the element before claiming a slot, so a
full queue has already moved from the arguments. Building it after the claim
would leave a claimed slot unpublished if the constructor threw, and stall every
later consumer. Without exceptions, or with a `noexcept` constructor, the
arguments stay untouched ([#575](https://github.com/hawk90/metl/issues/575)).

"Unchanged" is the load-bearing half. A `try_` form that half-applies and then
returns `false` is *worse* than one that asserts, because the caller's recovery
path then runs against corrupted state. This is why `try_assign`/`try_insert`
require a **forward** iterator: a single-pass source cannot be measured without
being consumed, so the promise could not be kept. That is a `static_assert` with
a named reason rather than an `enable_if`, because "no matching function for
call to `try_assign`" tells a user nothing.

### R2 — the name

The `try_` prefix is **reserved for, and required by,** R1's recoverable form. No
other public function returns a bare `bool`, pointer, `optional` or handle meaning
"the operation did not happen."

The name extends to two failures besides capacity. `try_parse_uint` and
`try_parse_int` report malformed input, and `parse_uint` and `parse_int` assert on
it. That is R1's pair with the same caller rule, because the caller decides whether
the text can be wrong. `try_call_once` reports that the initializer is running in
another context right now, so this call ran nothing. It has no asserting form,
because that state is normal: an interrupt that preempts the initializer reaches
it, and waiting there, as `std::call_once` does, would never return: the
initializer cannot resume until the interrupt does (`once_flag.hpp`).

A lookup is not a `try_` form. Its empty result answers "is it there?", and it
reports no operation that failed. The associative containers spell lookup one
way ([#162](https://github.com/hawk90/metl/issues/162)):

- `find` returns an iterator, or `end()`, as std's do.
- `find_value` returns a pointer to the mapped value, or null, on the two maps
  and on `lookup_table`. `lookup_table` has no iterators, so it has no `find`.
- `contains` returns the `bool`.

`find_value` and `contains` are the forms that cost nothing on Cortex-M. A
comparison with `end()` has to load the size.

### R3 — nodiscard

Every `try_X` is `METL_NODISCARD`. Dropping the result is the exact bug the pair
exists to prevent: `v.try_push_back(x);` as a statement is a silent overflow.

So is an asserting form whose return value is its only output: `parse_uint`
returns the value it parsed, and `format_uint` the span it wrote, which is the
only record of the text's length. `tools/source/check_api_contract.py` lists them as
`RESULT_ONLY`, each with its reason.

### R4 — the exception, and only this one

A `bool` that is **an answer to a question** rather than a failure report keeps
its plain name: `erase(key)` ("was it present") and
`object_pool::destroy(ptr)` ("was that a live slot") stay discardable, and
`contains`, `empty` and `full` are ordinary `[[nodiscard]]` queries.
`m.erase(k);` is a legitimate idiom and must not warn.

The full list lives in `tools/source/check_api_contract.py` as `BOOL_ALLOWLIST`, one
entry per name **with its reason**, so a future reader sees a decision rather
than an omission. Its `DISCARDABLE` subset -- the answers about an operation the
caller runs for its effect, such as `erase`, `fsm::dispatch` and
`coro::stepper::poll` -- must not be `METL_NODISCARD`. Every other entry is a
query that does nothing else and must be `METL_NODISCARD`, including private
helpers. The checker enforces both halves (#510). `atomic_ref`'s
`compare_exchange_weak`/`_strong` are `METL_NODISCARD` since 2.0.0 (#166),
although `std::atomic_ref`'s are not.

### R5 — where `try_pop` belongs

Underflow gets a `try_` form only where a pre-check is unavailable or unsafe —
that is, on the concurrent queues (`spsc_queue`, `mpmc_queue`), where
`if (!q.empty()) q.pop();` is a race. On a single-threaded container
`if (!v.empty()) v.pop_back();` is already exact, so no underflow twin is added.

### R6 — observers are `[[nodiscard]]`

`empty()`, `size()`, `capacity()`, `front()`, `back()`, `data()`, the iterator
accessors and a hook's `is_linked()` do nothing but return, so each is
`METL_NODISCARD`.

### R7 — what a `try_` form returns

A `try_` form returns what the operation produces, and on failure that
product's natural empty value. It uses `expected` only when the caller needs to
know *why* it failed:

| The operation produces | `try_` returns | On failure |
|---|---|---|
| nothing (a push, an assign, a resize) | `bool` | `false` |
| an object in storage METL hands out | `T*` | `nullptr` |
| a slot in a `handle_pool` | the handle | an invalid handle |
| an id (`event_dispatcher::try_subscribe`) | `optional<listener_id>` | `nullopt` |
| text it wrote (`try_format_*`) | `span<char>` | an empty span |
| a value from input that can be wrong in several ways (`try_parse_*`) | `expected<parsed<T>, parse_error>` | the reason |

Sequence and concurrent containers return `bool`. Associative containers
return `pair<iterator, bool>`, as `std::map::try_emplace` does, so "already
present" and "full" stay apart: `{it, false}` points at the element already
there, and `{end(), false}` means a new key did not fit. `emplace` returns the
same pair and asserts instead of returning `end()`. A new `try_` form picks its
row from this table; a shape not in it needs a reason recorded here.

### How it is enforced

R2, R3, R4 and R6 are mechanical and are checked by the **`api-contract`** job
(`tools/source/check_api_contract.py`), which also has a `--self-test` canary — a gate
that cannot fail is not a gate, the same argument as §8's `invariant_canary`. The
forward-iterator constraint in R1 is proved by compiling
`tests/compile_fail/forward_iterator_required.cpp` both ways and requiring the
single-pass arm to fail, the same shape as the `handle-atomics` capability gate.

R1's "both forms exist" half needs a human and is on the §4 checklist.
