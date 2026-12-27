# Contributing to METL

Thank you for your interest in contributing. METL targets deterministic,
embedded-oriented systems, so contributions are held to a high standard for
correctness, predictability, and portability.

## Is my change in scope?

Read [`docs/SCOPE.md`](docs/SCOPE.md) first. The test is not "does it work on an
MCU?" but whether the change keeps METL's five invariants: no heap, no
exceptions/RTTI, deterministic (bounded worst-case), header-only C++17, and
self-contained headers. Keep all five and the topic is in scope whatever it is;
break one and it is out of scope however embedded it sounds.

Two consequences worth knowing before you start:

- **A tier and its CI job arrive in the same PR.** If your change claims support
  for a target the CI matrix does not already cover, the job proving it belongs
  in your PR. No job, no tier.
- **Experimental work is welcome** under `metl::exp::` / `metl/exp/`, outside the
  umbrella header and outside the API stability promise.

## Reporting bugs

File bug reports as GitHub issues. A useful report includes:

- A short, self-contained reproduction.
- Compiler and target (host triple or MCU family).
- The exact CMake configuration used.
- Observed versus expected behavior.

### Labels and milestones

Every issue carries exactly one label, which says what kind of work it is:

| Label | For |
|---|---|
| `bug` | the library does something wrong |
| `enhancement` | something a user of the library gains |
| `documentation` | documents and header comments |
| `internal` | tests, CI, tools, refactoring: nothing a user sees |
| `dependencies` | set by Renovate, not by hand |

The milestone says which release it is for. An issue that will not be done, or
repeats another, is closed with that reason instead of a label.
`tools/repo/release_gate.py` warns about an issue in the release's milestone that
does not have exactly one label.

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
├── tools/              # pre_push.py, the local run of the checks below
│   ├── source/         # checks that only read the source and the docs
│   ├── host/           # checks that build on the host; mutants/, coverage, amalgamation
│   ├── target/         # ARM: size, stack, invariants, the QEMU runner
│   ├── repo/           # CI, commits, the changelog and releases
│   └── common/         # what several scripts share
├── test_package/
├── examples/           # one program per file, built and run by CMake
│   ├── zephyr/         # Zephyr app (metl_hello), built by west
│   └── esp-idf/        # ESP-IDF app (metl_hello), built by idf.py
├── zephyr/             # Zephyr module manifest + CMake/Kconfig shim
├── components/
│   └── metl/           # ESP-IDF component shim (idf_component_register + manifest)
├── docs/
├── .clusterfuzzlite/   # ClusterFuzzLite build for continuous fuzzing
└── .github/
```

## Building locally

```sh
cmake -B build -S . -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
ctest --test-dir build -j
```

With CMake older than 3.20, run `ctest` inside the build directory.

A release build is configured with `-DCMAKE_BUILD_TYPE=Release`. To enable
warnings-as-errors during development, add `-DMETL_WARNINGS_AS_ERRORS=ON`.

## Writing a test

A test is a program, `tests/<area>/<name>_test.cpp`, that returns 0 when it
passes. Add `<area>/<name>` to the list in [`CMakeLists.txt`](CMakeLists.txt).
There is no test framework: the same files also run on Cortex-M under QEMU, and
without exceptions. Checks come from
[`tests/metl_check.hpp`](tests/metl_check.hpp):

```cpp
#include <metl/fixed_vector.hpp>

#include "metl_check.hpp"

int main() {
  metl::fixed_vector<int, 4> v;
  CHECK(v.empty());
  CHECK(v.size() < v.capacity());
  v.push_back(7);
  if (CHECK(v.size() == 1u)) {
    CHECK(v[0] == 7);
  }
  return metl_test::exit_code();
}
```

- **Never report a failure as a number** (`return 17;`). A failed `CHECK` prints
  its file, line and expression, and both values of a comparison:
  `CHECK failed: v[0] == 7 (left = 8, right = 7)`.
- **One condition per `CHECK`.** `CHECK(a == 1 && b == 2)` works, but prints no
  values.
- **If a `CHECK` does not compile**, put parentheses around the whole expression:
  `CHECK((v == T{1, 2}))`, `CHECK(((a <=> b) < 0))`. Any expression works that
  way, but prints no values. Compare a pointer with `nullptr`, not `NULL`.
- **A failed check does not stop the test.** Where the next line would then be
  undefined behaviour, put it inside `if (CHECK(...))`.
- **A test that has nothing to check in some build** returns
  `metl_test::skip(...)`, so that it counts as skipped and not as passed.
- **To check that a `METL_ASSERT` fires**, use `metl_test::trips(...)` from
  [`tests/assert_trip.hpp`](tests/assert_trip.hpp).

## Code style

All C++ source is formatted with `clang-format` using the project
[`.clang-format`](.clang-format) configuration, at the **exact version**
pinned in `.pre-commit-config.yaml`, which the CI `lint` job runs too. Use the pinned pre-commit hook rather than
whatever `clang-format` is on your `PATH` -- a different major version reformats
lines the CI one leaves alone:

```sh
pipx install pre-commit && pre-commit install   # once
pre-commit run clang-format --files $(git diff --name-only --diff-filter=ACMR | grep -E '\.(hpp|cpp)$')
```

Format only the files you changed; do not reformat whole headers by hand.

The same hooks run `ruff` on the Python tools, and `actionlint`, `shellcheck`
and `zizmor` on the workflows and shell scripts. A rule that is off says why in
`ruff.toml`, `.github/actionlint.yaml` or `.github/zizmor.yml`.

## Static checks

Run `clang-tidy` over changed translation units. The project ships a
`.clang-tidy` configuration; please address new diagnostics introduced by
your change rather than disabling them globally. CI compares the findings with
a **baseline of accepted findings** (`tools/host/clang_tidy_baseline.txt`, checked by
`tools/host/clang_tidy_report.py --baseline`): a finding it does not list fails, and
so does an entry whose finding is gone, so a change that fixes a finding
deletes or lowers its entry in the same change. The failure prints the exact
line to write, because CI's clang-tidy is usually not the local one. Patterns that have tripped it: a forwarding reference
that is not `std::forward`ed, an rvalue-reference parameter that is not
`std::move`d, identical `if constexpr` branch bodies, `!(a && b)` inside
`METL_HARDEN`/`METL_ASSERT`, and a function name ending in `_`.

## Before you push

`pre-commit install` also registers a **pre-push hook**, `tools/pre_push.py`,
which runs most of the CI checks that can run on a workstation before the push
leaves it. It tests the commit you push, so commit or stash every edit and
untracked file first. What it runs, and what stays on CI and why, is listed at
the top of that script. A few minutes cold, less once its `build-prepush.noindex/`
directories are warm; `--quick` stops after the source gates. A branch that
changes `include/` also builds and runs the last release's tests and examples
against its headers (`tools/host/check_source_compat.py`), about two minutes more.
That step finds the release by its `vX.Y.Z` tag and fails without one, so keep
tags fetched (`git fetch --tags`). `git push --no-verify` skips the hook; CI
still runs everything.

The hook's Python tools use only the standard library, except one:
`tools/source/check_antipatterns.py` reads YAML, so it needs PyYAML
(`python3 -m pip install pyyaml`, or your system's `python3-yaml` package).

## Anti-patterns

[`tools/source/antipatterns.yaml`](tools/source/antipatterns.yaml) lists the patterns that
caused METL bugs: the symptom, the cause, the fix, and the issue that found
each one. Read it before you change storage layout, zero-capacity paths or
compiler hints. When a bug's cause is a pattern that could be written again,
add an entry in the same PR. Give it a `check` regex if the text shows it, or
a `caught_by` naming the CI job or test that does. `tools/source/check_antipatterns.py`
runs every check at each push.

## Gates

Beyond build and tests, CI runs scripts that each hold one claim of the
repository. `tools/pre_push.py` runs the ones that need no CI toolchain; run the
others your change touches:

| Script | Holds | Typical trigger |
|---|---|---|
| `tools/source/check_api_contract.py` | `try_*` naming / `[[nodiscard]]` rules | a new function returning `bool` (a query goes in its `BOOL_ALLOWLIST` with a reason) |
| `tools/source/check_progress_guarantee.py` | every public header states its progress guarantee | a new public header |
| `tools/source/check_conformance.py` | every public header is in the conformance registry (`tests/conformance/`), or says why no property applies | a new public header; a new type that holds user objects gets an adapter |
| `tools/source/check_erase_if_registered.py` | a type with an `erase_if` passes it on to the shared properties in `tests/conformance/` | a new `erase_if`; its adapter needs one too |
| `tools/host/check_compile_fail.py` | every user-facing `static_assert` is pinned by a case in `tests/compile_fail/` | a new `static_assert` outside `detail::` |
| `tools/source/check_docs.py` | `metl::` names, links and examples are real, and the README states no test count | docs edits; write the rule ("every test except the deny-list"), never a figure |
| `tools/host/check_mutants.py --build-dir <dir>` | the test suite still kills planted bugs | changing a function the mutants anchor on (e.g. a signature); a new mutant is a new file, `tools/host/mutants/<name>.py` |
| `tools/target/check_type_sizes.py --cpu cortex-m3` | the flash of each public type alone is exactly the recorded one | a new public header needs a block in `tests/embedded/type_size_probe.cpp`; after a change that is meant to move a size, run it with `--update` for both cores and say why in the commit |
| `tools/repo/check_ci_gate.py` | `ci-gate` fans in every CI job, and `main-gate` every `main.yml` job | a new CI job |

A new header under `include/metl/detail/` must also be added to
`include/metl/metl.hpp` (the umbrella test covers `detail/`).

## Sanitizers

All host tests must pass cleanly under AddressSanitizer and
UndefinedBehaviorSanitizer:

```sh
cmake -B build-san -S . \
    -DMETL_ENABLE_ASAN=ON \
    -DMETL_ENABLE_UBSAN=ON \
    -DMETL_WARNINGS_AS_ERRORS=ON
cmake --build build-san -j
ctest --test-dir build-san -j
```

If your change involves concurrency primitives, also verify it under
ThreadSanitizer (`-DMETL_ENABLE_TSAN=ON`, configured separately).

## Test requirements

- Every public API must be covered by at least one test.
- Host-only tests are acceptable; tests must not require target hardware.
- Tests live under [`tests/`](tests/) and are registered by adding them to the
  `_metl_tests` list in the root `CMakeLists.txt` (or with `metl_cc_test()` when
  they need options). Tests run freestanding on QEMU too unless listed, with a
  reason, in `tools/target/run_qemu_tests.py`'s deny-list.
- New tests must pass under the sanitizer configuration above.
- **A regression test must fail first.** Run it against the unfixed headers
  (`git archive origin/main include | tar -x -C <dir>`), compiled on its own,
  and show it failing; a test that has never been red proves only that it
  compiles. For lifetime bugs, detect dead or moved-from objects with a type
  that poisons itself or registers its address -- a "destroyed" flag written in
  a destructor is a dead store the optimiser removes.

## Pull request checklist

Before requesting review:

- [ ] Build is warning-clean with `-DMETL_WARNINGS_AS_ERRORS=ON`.
- [ ] `ctest` passes locally.
- [ ] Tests pass under ASAN + UBSAN.
- [ ] `clang-format` (pinned hook) and `clang-tidy` have been run; the gates
      above that your change touches pass.
- [ ] A bug fix comes with a regression test that failed before the fix.
- [ ] A change to code under `include/` adds a fragment in
      [`changelog.d/`](changelog.d/README.md) -- not an entry in
      `CHANGELOG.md`, which is written from the fragments at release. One no
      user can notice, such as a refactor, uses the type `internal`. A change
      that breaks or silently alters existing code says so -- after 1.0 that
      means a new major version (see README "Status").
- [ ] Public API changes are documented in headers and, where appropriate,
      in [`README.md`](README.md).
- [ ] The [`docs/SCOPE.md`](docs/SCOPE.md) invariant checklist is satisfied —
      including a stated progress guarantee (wait-free bounded / lock-free /
      blocking bounded) in every public header
      (`tools/source/check_progress_guarantee.py`), and a CI job for any new tier.

## Commit messages

Follow the [Conventional Commits](https://www.conventionalcommits.org/) format:

```
<type>[(<scope>)][!]: <subject>

[optional body]

[optional footer]
```

| Type | For |
|---|---|
| `feat` | a new type, function or option |
| `fix` | a bug fix |
| `perf` | faster or smaller, same behaviour |
| `refactor` | restructuring with no behaviour change |
| `docs` | documentation only |
| `test` | tests, fuzz harnesses (`test(fuzz)`) |
| `ci` | workflows, CI tooling, the gates |
| `build` | CMake, packaging, toolchain files |
| `chore` | everything else: dependency bumps (`chore(deps)`), releases (`chore(release)`) |
| `revert` | reverting an earlier commit |
| `style` | formatting only |

The scope is optional and lowercase -- usually the header or area
(`fix(spsc_queue)`, `ci(release)`). A `!` before the colon marks a breaking
change, which after 1.0 means a new major version. The subject is imperative,
at most 72 characters, with no trailing period:

```
feat(fixed_vector): add insert_range overload
fix(spsc_queue): correct memory order on pop
docs(readme): document CMake integration
```

`tools/repo/check_commit_message.py` holds the rule. `pre-commit install` runs it as
a commit-msg hook, and CI runs it on every **pull-request title** (`pr-title`,
a required check): pull requests are squash-merged with the title as the commit
subject, so the title is what lands on main. Reference issues in the footer
with `Closes #NNN` where appropriate.
