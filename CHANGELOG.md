# Changelog

All notable changes to METL are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [2.0.0] - 2026-12-27

**Highlights.** METL 2.0. The API now uses the standard library's words and rules
wherever they fit: `find` returns an iterator, `try_emplace` returns a pair, and
`optional`, `expected` and `span` convert and compare as std's do. Everything
1.15.0 deprecated is gone. On ARM the containers and the lock-free queues need less
memory, and small `optional` and `expected` values return in a register. A program
and a library built with different METL settings no longer link, instead of
quietly running with the wrong checks. For the final step, seven small versions of
real products, from a battery pack to a firmware update, run on four Cortex-M cores
under QEMU.

**No release is tested on a physical board.** QEMU does not show caches, DMA, bus
timing or power: check those on your hardware.

**Upgrading from 2.0.0-rc.1.** Rebuild everything: the ABI namespace is now
`metl::v2::h...`, without `rc1_`. Nothing else changes.

**Upgrading from 1.15.0.** First build on 1.15.0 without deprecation warnings: each
one names its replacement. Then most changes stop the compiler or the linker, and the
sections of the pre-releases below describe each one. These compile and run
differently, so look for them:

- *Checks.* A build that does not set `METL_HARDENING` is FAST even without `NDEBUG`.
  Set `METL_HARDENING_LEVEL=2` in CMake to keep the Debug checks.
- *Checks.* `arena_allocator::allocate` and `monotonic_buffer::allocate` assert where
  they returned null. Use `try_allocate` to test for failure.
- *Checks.* An element constructor that inserts into the container it is being inserted
  into stops the program. It corrupted memory before.
- *Order.* The unordered containers iterate in another order, and their
  `bucket_count` is half what it was.
- *Order.* `handle_pool` reuses freed slots oldest first.
- *Moves.* A container that was moved from is valid, but do not count on it being
  empty: call `clear()` or assign to it. Moving a whole `flat_set`,
  `static_unordered_set` or `fixed_priority_queue` empties the source if it throws
  part-way.
- *Types.* `metl::span(array)` of a `std::array` has a fixed extent.
- *Types.* An `unexpected` assigned to an `expected` whose value can be built from
  anything stores the error.
- *Types.* `fsm` reads its tables by reference, so they must live as long as it does.
- *Types.* A comparator, hasher or key equality with a const and a non-const call
  operator has the const one called.
- *Memory.* On Cortex-M, `spsc_queue`, `spsc_byte_ring` and `mpmc_queue` are aligned
  to 8, not 64. A ring that feeds DMA on a Cortex-M7 should name its line size:
  `spsc_byte_ring<N, 32>`.
- *Memory.* A set of one- or two-byte keys can take more memory. Use a `metl::bitset`.
- *Build.* Under `add_subdirectory` or `FetchContent`, METL's tests and docs are not
  built.

### Fixed

- MSVC no longer warns about unreachable code (C4702) in a protothread that loops
  with `for (;;)` and never ends. Other compilers get the same code as before (#923).

## [2.0.0-rc.1] - 2026-12-26

**Highlights.** The first release candidate of 2.0: no further break is planned,
and until 2.0.0 the library changes only to fix bugs. A container whose elements
have trivial destructors now has one too, so a global container costs less flash
and registers nothing to run at exit.

**Upgrading from 2.0.0-alpha.5.** Rebuild everything: rc.1's ABI namespace is
`metl::v2::rc1_...`, so an object built against alpha.5 does not link with one
built against rc.1. No API was removed or renamed. Code that asks about a type can
get another answer:

- `std::is_trivially_destructible` is true for a container of trivially
  destructible elements (some containers keep a destructor under AddressSanitizer
  and at `METL_HARDENING_DEBUG`);
- `std::is_trivially_copyable` is true for such a container that can be neither
  copied nor moved, such as `spsc_queue<int, N>`;
- a class derived from `flat_map` or `flat_set` can be larger, because its members
  no longer reuse the base's tail padding.

### Changed

- A container whose elements have trivial destructors now has one too, so an
  object at namespace scope no longer registers a destructor through
  `__cxa_atexit`. That covers `fixed_vector`, `fixed_stack`,
  `fixed_priority_queue`, `fixed_deque`, `fixed_queue`, `ring_buffer`, the flat
  and unordered maps and sets, `spsc_queue` and `mpmc_queue`. Three such globals
  in one Cortex-M3 image took 296 B less flash with ARM GCC 14.2. Copying and
  passing a container work as before (#271).
- `flat_map<Key, T, 0>` is now the size of its `size()` alone, as `flat_set` is:
  8 B instead of 16 B on a 64-bit host (#271).
- **Breaking (ABI):** the 2.0.0-rc.1 tree opens `metl::v2::rc1_h<level>_noexc<0|1>_tabi<0|1>` (#717). An object built against 2.0.0-alpha.5 no longer links with one built against this tree, so rebuild everything.

## [2.0.0-alpha.5] - 2026-12-25

**Highlights.** The fifth 2.0 pre-release: one hardening level for a whole
project, and ten fixes. The level is set once, in CMake, Kconfig or Conan, and a
target that asks for another one does not compile. At `METL_HARDENING_DEBUG` a
container now stops when an element's own code changes it in the middle of an
operation. `ring_buffer` and `fixed_deque` hand out their elements as two spans.
Every header comment was checked against the code, and METL's types are now
compared with the standard library's on the same compile-time questions.

**Upgrading from 2.0.0-alpha.4.** Rebuild everything: alpha.5's ABI namespace is
`metl::v2::alpha5_...`, so an object built against alpha.4 does not link with one
built against alpha.5. One change can fail to compile: `METL_CRC_TABLE`,
`METL_ASSERT_STRINGS`, `METL_NO_EXCEPTIONS` and `METL_INTRUSIVE_PTR_TRIVIAL_ABI`
defined to anything but 0 or 1. These compile and behave differently:

- an element constructor that inserts into the container it is being inserted
  into stops the program; it corrupted memory before;
- at `METL_HARDENING_DEBUG`, so does any other element code that changes the
  container running it;
- on a 32-bit target, a map or set with 64-bit enum keys may iterate in another
  order (the order was never specified);
- `send_event()` takes one instruction more on ARM.

### Added

- One hardening level for a whole project (#679): `METL_HARDENING_LEVEL` in CMake, a Kconfig choice for Zephyr and ESP-IDF, and the Conan option `hardening_level`. Every target that uses METL gets the level, and one that defines `METL_HARDENING` to another value does not compile. Until now the linker had to notice, and it cannot when a function only returns a METL type. A METL installed with a level passes it on to the projects that find it. Without the setting nothing changes. A build system of your own can define `METL_PROJECT_HARDENING` for every file.
- `ring_buffer::as_spans()` and `fixed_deque::as_spans()` (#823): the elements as two contiguous spans, oldest first, for a `memcpy`, a CRC or a transmit. The second span is empty when the ring has not wrapped.
- At `METL_HARDENING_DEBUG` the containers stop when code of an element (a constructor, copy, move, destructor, comparison, comparator or hasher) changes the container running it (#843). The destructor of an element removed by a pop, `erase` or `clear` may still remove others. The other levels gain no code and no RAM.

### Changed

- **Breaking (ABI):** the 2.0.0-alpha.5 tree opens `metl::v2::alpha5_h<level>_noexc<0|1>_tabi<0|1>` (#717). An object built against 2.0.0-alpha.4 no longer links with one built against this tree, so rebuild everything.

### Fixed

- `metl::erase_if` on `flat_map` and `flat_set` no longer skips an element when the destructor of an erased element erases another one (#832).
- Assigning to a `fixed_function` or `fixed_any_invocable` whose old target stores another target in it from its destructor destroys that target too; it was overwritten without its destructor running (#833).
- `METL_CRC_TABLE`, `METL_ASSERT_STRINGS`, `METL_NO_EXCEPTIONS` and `METL_INTRUSIVE_PTR_TRIVIAL_ABI` accept only 0 or 1. Another word, such as `ON`, was read as 0 and turned the feature off without a diagnostic; it is now a compile error (#835).
- `container = {}` compiles for a container whose elements can be moved but not copied; it was ambiguous (#836).
- `send_event()` executes a `DSB` before `SEV` on ARM, so another core it wakes sees the flag stored before the call. It costs one instruction per call (#837).
- `static_unordered_map` and `static_unordered_set` use all bits of an enum key that is wider than `std::size_t`, as they do for an integer key. On a 32-bit target, enum keys that differed only in the high word shared one bucket (#838).
- An element constructor that inserts into the container it is being inserted into aborts instead of corrupting memory, in `flat_map`, `flat_set`, `static_unordered_map`, `static_unordered_set` and `fixed_vector::emplace` before the end (#839).
- Under AddressSanitizer, `fixed_vector` poisons its unused tail again after an element's move throws in `emplace`, `erase` or `swap`, so an access past `size()` is still reported (#841).
- `*std::move(o)` on a const `optional` is usable in a constant expression in C++20, like the other const accessors (#842).
- Move assignment of `fixed_vector`, `ring_buffer`, `fixed_deque`, `fixed_queue`, `fixed_stack` and `fixed_priority_queue`, and `swap` of `fixed_vector`, `optional`, `expected` and `unexpected`, are `noexcept` also when the element's move assignment can throw, which they never call (#849).

## [2.0.0-alpha.4] - 2026-12-23

**Highlights.** The fourth 2.0 pre-release: the last planned break, and a sweep
for bugs. `static_unordered_map` and `static_unordered_set` keep each element in
one place for as long as it is held: inserting no longer rebuilds a table or
invalidates anything, and a map of two `uint32_t` takes about half the memory.
The types that hold user elements were run with an exception at every step and a
destructor that calls back; the double destructions, stale positions and wrong
elements that found are fixed. `try_parse_*` can report where a number ended.
2.0 is not final, but every break planned for it is in.

**Upgrading from 2.0.0-alpha.3.** Rebuild everything: alpha.4's ABI namespace is
`metl::v2::alpha4_...`, so an object built against alpha.3 does not link with one
built against alpha.4. One change can fail to compile: a constant
`bitfield::encode_enum` value too wide for its field. These compile and behave
differently:

- the unordered containers' `bucket_count` is half what it was, and elements
  are iterated in another order (the order was never specified);
- a set of one- or two-byte keys can take more memory than before; use a
  `metl::bitset` for those;
- a comparator, hasher or key equality with separate const and non-const call
  operators has its const one called;
- moving a whole `flat_set`, `static_unordered_set` or `fixed_priority_queue`
  empties the source if it throws part-way.

### Added

- `try_parse_uint`, `try_parse_int`, `try_parse_hex`: a second form, `try_parse_uint<T>(text, rest)`, sets `rest` to the text after the number whatever the result, so a caller can skip a number that is `out_of_range` and read on (#765). The existing forms are unchanged for callers.

### Changed

- **Breaking (ABI, layout):** `static_unordered_map` and `static_unordered_set` keep their elements in `Capacity` slots and find them through chains of slot numbers, instead of open addressing over twice as many slots (#699). On Cortex-M a `<uint32_t, uint32_t, 200>` map goes from 4232 bytes to 2092, and its worst insert, measured over repeated erase and insert, from 13,596 instructions to 73: no insert rebuilds the table any more.
  - No insert and no erase moves another element, so pointers, references and iterators to it stay valid. Before, inserting a new key could invalidate all of them.
  - `bucket_count` is `Capacity` rounded up to a power of two; it was twice that.
  - A hasher that throws during an insert leaves the container as it was. Before, it could empty it.
  - Costs: erasing an integer key takes about 11 instructions more, and a set of one- or two-byte keys can get larger (`static_unordered_set<uint8_t, 256>`: 648 to 1320 bytes; a `metl::bitset<256>` holds the same in 32).
- **Breaking (ABI):** the 2.0.0-alpha.4 tree opens `metl::v2::alpha4_h<level>_noexc<0|1>_tabi<0|1>` (#717). An object built against 2.0.0-alpha.3 no longer links with one built against this tree, so rebuild everything. The prefix now moves right after a pre-release is tagged, instead of in the next release commit, so no development tree shares a name with the tag before it.
- `flat_map`, `flat_set`, `static_unordered_map`, `static_unordered_set`: the headers now say where `erase(key)` differs from `std`: it returns `bool`, and given a key of another type it erases one matching element, not all (#785). Behavior is unchanged.
- The ABI documentation no longer promises a link error for a function that only returns a METL type, or takes one inside another struct: those link across configurations (#796).
- `static_unordered_map`: the header now names a GCC 9 limit: when constructing a mapped value throws, that compiler leaks what the new key owns (GCC PR 66139, fixed in GCC 10). Behavior is unchanged (#805).
- `fixed_vector`: the header now says that a destructor must not remove elements during a multi-element `insert`; if it empties the vector, the program stops at `METL_HARDEN` as before (#816).
- `flat_map`, `flat_set`, `static_unordered_map`, `static_unordered_set`: the headers now say that an element whose relocation copies it (a map's key, or a type without a move constructor) must not use the container from its destructor (#820). In the unordered containers that holds only during `swap`, the one operation that relocates elements. Behavior is unchanged.

### Fixed

- MSVC at `/W4 /WX`: `optional`, `expected` (all three forms), `flat_map`, `static_unordered_map` and `lookup_table` build with an over-aligned element (#784). They put it beside a smaller member, which pads them, and MSVC reported that as C4324 inside METL's header, so the consumer could not build. MSVC's standard library disables C4324 in its own headers; METL now does the same around exactly these definitions. Code generation is unchanged, and the other containers never warned.
- CMake: `find_package(metl)` works after an install with a non-default `CMAKE_INSTALL_INCLUDEDIR` (#791). The exported target also named `<prefix>/include`, which did not exist.
- `spsc_queue`, `mpmc_queue`: an element type aligned past the cache line compiles on Clang (#792). The layout for other element types is unchanged.
- `fixed_string`: `append(span)` and `try_append(span)` copy the right bytes when the span views the string's own characters together with its terminator (#793). The length was right, but the last byte appended was the string's first appended character instead of the NUL.
- `flat_map`, `flat_set`, `static_unordered_map`, `static_unordered_set`: an exception from the const call operator of a comparator, hasher or key equality reaches the caller (#794). When the functor also had a non-const call operator marked `noexcept`, the lookups were `noexcept` and the program terminated.
- `flat_map`, `flat_set`: every comparison uses the comparator's const call operator, on const keys. Some calls from non-const members picked the non-const overload, so a comparator whose overloads differ may see different calls.
- `fixed_priority_queue`: the comparator is called on const elements (#794). An overload for non-const elements that threw terminated `pop()`.
- `fixed_vector`: both `erase` overloads return `end()` when a destructor they ran removed the elements after the erased ones (#795). They returned the old position, past `end()`.
- `bitfield::encode_enum`: a constant-evaluated enum value that does not fit the storage type is a compile error, like any other too-wide value (#797). It was narrowed first, so 257 in a `std::uint8_t` field compiled as 1. This is a source break for code that relied on it. Run-time values are masked as before.
- `expected<T, E>::transform`: a callback that returns `void` compiles and gives an `expected<void, E>`, as it already did for `expected<void, E>` and as std's does (#798).
- `static_unordered_map`, `static_unordered_set`: while `clear()` or the container's destructor runs, an element's destructor finds and can erase every element still in the table (#801). Elements whose hashes collided with one already destroyed were iterated over, but `contains` and `erase` missed them.
- `flat_set`, `static_unordered_set`, `fixed_priority_queue`: if moving an element, or hashing one, throws while the whole container is moved, the source is emptied before the exception propagates (#802). It kept the moved-from elements, so a set could hold one key twice and `top()` could return an element that was not the greatest. Elements that had not been moved yet are now dropped too.
- `flat_map`, `flat_set`, `static_unordered_map`, `static_unordered_set`: an element whose destructor erases itself from the container is no longer destroyed twice when an operation throws part-way (#803). The container now reports itself empty before it destroys what is left. The same holds for `fixed_priority_queue`.
- `fixed_vector`, `fixed_stack`: `swap` of two different sizes no longer destroys an element twice when a destructor it runs removes elements (#814). It needed an element without a move constructor.
- `fixed_vector`, `fixed_stack`, `ring_buffer`, `fixed_deque`, `fixed_queue`: `swap` no longer uses an element that a destructor removed during the swap (#815). It needed an element without a move constructor.
- `fixed_function`, `fixed_any_invocable`: assignment no longer crashes when the old target's destructor empties the wrapper being assigned from (#818).
- `fixed_function`, `fixed_any_invocable`: `swap` no longer destroys a target twice when its destructor resets the wrapper (#819). It needed a target whose move is a `noexcept` copy.

## [2.0.0-alpha.3] - 2026-12-13

**Highlights.** The third 2.0 pre-release: the API vocabulary. The associative
containers speak std's: `find` returns an iterator (the pointer form is
`find_value`), and `try_emplace` / `emplace` return `std::pair<iterator, bool>`.
`fixed_string(const char*)` and the fixed-extent `span` constructors are
explicit, as std's are. `optional` and `expected` follow std's converting,
explicit and assignment rules, and `<metl/type_traits.hpp>` keeps only
`storage_for` and `remove_cvref_t`. Types that something else holds by address
(`event_dispatcher`, `fsm`, `coro::stepper`, `coro::protothread`) can no longer
be copied or moved. A pre-release now has its own ABI namespace. 2.0 is not
final: alpha.4 takes the remaining decisions that would break after 2.0.

**Upgrading from 2.0.0-alpha.2.** Most changes here are source breaks that fail
to compile. Four compile and behave differently; their entries say so:

- `span` CTAD from a `std::array` deduces a fixed extent;
- `fsm` reads its tables by reference, so a table changed or destroyed after
  construction is seen as it is at each dispatch;
- assigning an `unexpected` to an `expected` whose `T` is built from anything
  stores the error, as std does;
- `coro::stepper` given a `step()` result outside `step_result`.

Rebuild everything: alpha.3's
ABI namespace is `metl::v2::alpha3_...`, so an object built against alpha.2
no longer links with one built against alpha.3, instead of linking and
disagreeing about return types.

### Added

- `ring_buffer`, `fixed_deque`, `static_unordered_map` and `static_unordered_set`: iterators of two different containers compare unequal, as pointers into two arrays do (#780). The behaviour is unchanged; it is now stated in each header and pinned by a test. The standard leaves this comparison undefined.

### Changed

- `event_dispatcher::subscribe` asserts when the dispatcher is full and returns the `listener_id`
  itself (#155); `try_subscribe` keeps the `optional`, and its `nullopt` now means only "full". Both
  assert on an empty listener, which `subscribe` used to report as `nullopt`, the same as full.
  Breaking, loudly: `if (id)`, `id.value()`, `*id` and `id.has_value()` on `subscribe`'s result no
  longer compile. Not caught by the compiler: code that passed a listener that may be empty to
  `try_subscribe`, and took `nullopt` for "nothing subscribed", now stops at the assert; test the
  listener first. Where `METL_ASSERT` is compiled out, `subscribe` on a full dispatcher or with an
  empty listener gives the invalid id and stores nothing. Upgrading from 1.x: write `try_subscribe`
  where full is recoverable, keep `subscribe` where it is a bug.
- **Breaking (source):** `fixed_string(const char*)` is `explicit` (#161), and `fixed_string(std::nullptr_t)` is deleted. A literal no longer converts on its own, so a too-long literal passed for a `fixed_string<4>` parameter cannot hide its assert in the call. Each of these now fails to compile: `f("abc")` for a `fixed_string` parameter, `fixed_string<8> s = "abc";`, `s = "abc";`, `return "abc";` from a function returning `fixed_string` (or `optional<fixed_string>` / `expected<fixed_string, E>`, which convert only where `T` does), a literal in a brace-initialized aggregate member (`record r{"abc"};`), and `fixed_string<8> s(nullptr);` or `s(0)`, which stopped at the null check at run time. The same holds where a container takes a `fixed_string` element or key by value: `fixed_vector<fixed_string<8>>::try_insert(pos, "abc")`, `ring_buffer<...>::try_push_back("abc")`, and `find`, `contains` or `erase` with a literal on `flat_map`, `flat_set` or `static_unordered_map` keyed by `fixed_string`. The emplace forms (`try_emplace("abc", 1)`, `emplace`) still build the element in place and compile. Write `fixed_string<8>("abc")`, `fixed_string<8> s("abc");` or `s.assign("abc")`; for lookups, pass `fixed_string<8>("abc")`, or key a `flat_map` with `std::less<>` to look up a literal directly. Comparisons with text (`s == "abc"`, `"abc" < s`) are unchanged: they read the literal in place.
- **Breaking (source):** `span`'s fixed-extent constructors follow std::span's `explicit(extent != dynamic_extent)` (#161). A `span<T, N>` from a pointer and count, an iterator pair, a container of run-time size (such as `fixed_vector`), or a dynamic `span<T>` must be spelled out: `span<int, 4>(v)`. Those only check the size at run time, and passing one for a `span<int, 4>` parameter used to compile and assert. A `std::array` is checked at compile time instead: `std::array<int, 3>` no longer converts to `span<int, 4>` at all, and a matching one still converts implicitly. As in std::span, only `std::array` has a static size: any other container, even one that specializes `std::tuple_size`, takes the run-time path. C arrays are unchanged.
- **Breaking (source), silent:** CTAD from a `std::array` deduces its size as the extent, as std::span's guides do: `metl::span(arr)` for a `std::array<int, 3>` is `span<int, 3>`, no longer `span<int>`. It still converts implicitly to `span<int>`, but code that depends on the deduced type changes without an error: overload resolution between `f(span<int>)` and `f(span<int, 3>)` now picks the second, `if constexpr (S::extent == dynamic_extent)` takes the other branch, `sizeof` of the span shrinks to one pointer, and `as_bytes` returns a fixed-extent span. Code that names the old type, or assigns a dynamic span to the deduced variable, stops compiling. Write `metl::span<int>(arr)` to keep the dynamic extent.
- **Breaking (source):** `fixed_vector::try_insert` (all four overloads) and positional `try_emplace` return `bool` instead of an iterator, like every other sequence container's `try_` form (#161). The iterator could not mark a refusal: an empty count or range insert at `end()` succeeds and returned `end()` too, so `== v.end()` read it as a failure. Comparing the result with `end()` now fails to compile on clang and GCC (a `bool` does not compare with a pointer), which is the point; under GCC's `-fpermissive` it is only a warning, so build without it while migrating. `if (v.try_insert(...))`, true even on failure before (a non-null pointer), is now correct, and so changes meaning silently, towards correct. A discarded result still compiles and does what it did. To migrate: `if (v.try_insert(p, x) == v.end())` becomes `if (!v.try_insert(p, x))`; for the iterator, take the index first, `auto i = p - v.begin();`, and use `v.begin() + i` after a successful insert.
- **Breaking (source):** `find` returns an iterator on `flat_map`, `flat_set`, `static_unordered_map` and `static_unordered_set`, or `end()` for an absent key, as std's containers do (#162). `s.find(k) != s.end()` now answers correctly on all four. On `flat_set` it used to be true for every key, because `find` returned `nullptr` and the iterator was a pointer (#641). The pointer form is now `find_value`, on the two maps. `find_iterator` is gone; `find` is that function now. `lookup_table` has no iterators, so its `find` is renamed `find_value` too. Every old use fails to compile; none changes meaning silently (a probe of 30 idioms × 4 containers × clang/GCC × C++17/20 found none). To migrate:

  | before | after |
  |---|---|
  | `if (auto* v = m.find(k)) use(*v);` | `if (auto* v = m.find_value(k)) use(*v);` |
  | `m.find(k) != nullptr`, `s.find(k) != nullptr` | `m.contains(k)`, `s.contains(k)` |
  | `const auto* p = s.find(k); use(*p);` (a set) | `auto it = s.find(k); if (it != s.end()) use(*it);` |
  | `m.find_iterator(k)` | `m.find(k)` |
  | `table.find(k)` (`lookup_table`) | `table.find_value(k)` |

  On Cortex-M, `find_value` and `contains` cost the same as the old pointer `find` or less (local ARM GCC 16.2 and clang 23, `-Os`). `find(k) != end()` costs 4 to 14 bytes more per call site, because it loads the size to form `end()`.
- **Breaking (source):** the iterator of `flat_map` and `flat_set` is a class, not a pointer. It is the same size and has the same operations, and it is a contiguous iterator in C++20. It no longer converts to or from a pointer: use `&*it` or `it.operator->()` for the address, and `begin() + n` for a position. `erase` no longer checks that a position lies on an element boundary, because only a pointer cast could make one that does not. It still checks that the position is one of this container's elements. Dropping the check makes `erase_if` on the flat containers 20 to 24 bytes smaller on Cortex-M.
  An expression that changes a flat container and also reads its `end()`, such as `m.erase(it) == m.end()`, has no defined evaluation order. With a pointer iterator, GCC and clang happened to read `end()` after the erase. Now `==` is a function call, and GCC on x86-64 evaluates its arguments right to left: it reads the old `end()`, and the comparison is false. Read `end()` in a separate statement.
- **Breaking (source):** `try_emplace`, `emplace` and `try_insert_or_assign` on `flat_map`, `flat_set`, `static_unordered_map` and `static_unordered_set` return `std::pair<iterator, bool>`, as std's do (#162). The old `bool` could not tell "already present" from "full". Now:
  - a new key gives `{iterator to it, true}`;
  - a present key gives `{iterator to the element already there, false}`, and is found even when the container is full;
  - a new key with no room gives `{end(), false}` from the `try_` forms. `emplace` asserts instead, as before.

  `try_insert_or_assign`'s `bool` now means what std's does: "inserted rather than assigned". It used to mean "it fit", which was also true for an assignment; an assignment now gives `{iterator, false}`. `insert_or_assign` still returns a reference.

  Every old use as a `bool` or a reference fails to compile. Only a discarded result still compiles, such as `(void)m.try_emplace(k, v);` or `m.emplace(k, v);`, and it does what it did, except that `emplace` of a present key on a flat container no longer asserts (below). That is from a probe of 22 idioms × 2 containers × clang/GCC × C++17/20. To migrate:

  | before | after |
  |---|---|
  | `if (m.try_emplace(k, v))` | `if (m.try_emplace(k, v).second)` |
  | `if (!m.try_insert_or_assign(k, v))` (full) | `if (m.try_insert_or_assign(k, v).first == m.end())` |
  | `auto& e = m.emplace(k, v);` | `auto& e = *m.emplace(k, v).first;` |
  | `m.try_emplace(k, v); auto* p = m.find_value(k);` | `auto [it, inserted] = m.try_emplace(k, v);` |

  Measured on Cortex-M with ARM GCC 14.2, the compiler CI uses, at `-Os` on M0 to M7:
  - Where the insert is inlined into the caller, which is usual when a container is filled from one or two places, the pair costs nothing. Three inlined inserts in one function cost 0 to 4 bytes less than before. The size probe shrinks by 4 to 8 bytes on M3, M4 and M7. On M0 it grows by 24 bytes, because Thumb-1 has eight low registers and the iterator held across the loop spills to the stack.
  - Where the insert stays out of line, a call site that reads only `.second` costs 8 to 12 bytes more, because a pair comes back through memory.
  - A call site that goes on to use the element saves the second lookup. That is 10 to 14 bytes on `flat_map` and 34 to 36 on `static_unordered_map`.
  - A translation unit holding those call sites and the insert code they use is 20 to 28 bytes larger on `flat_map`, and between 6 bytes smaller and 4 bytes larger on `static_unordered_map`.
- **Changed:** `emplace` on `flat_map` and `flat_set` with a key that is already present returns the element there, as the unordered containers already did. It used to trip an assertion. The unordered containers' `emplace` now finds the key and its slot in one probe sequence instead of two.
- `fixed_function` and `fixed_any_invocable` reject a callable larger than `Capacity` at compile time
  (#164). The converting constructors and `operator=` leave overload resolution, as they already did
  for an over-aligned callable, so `std::is_constructible`, `std::is_convertible` and
  `std::is_assignable` answer false; `assign` `static_assert`s with the reason. `try_assign` is
  removed; `fits<F>` answers "does it fit" as a constant. Breaking, loudly: `try_assign` calls no
  longer compile, and neither does converting from a larger-capacity wrapper, even an empty one. The
  error for `f = big{}` is "no viable overloaded '='"; call `assign` to see why. Before, `f = big{}`
  asserted, and at `METL_HARDENING=0` silently kept the old target.
- `fsm` references its transition and hook tables instead of copying them (#164): a `static const`
  table now stays in flash only, and `sizeof(fsm)` shrinks. On Cortex-M4 (ARM GCC 14, one-byte state
  and event types) `fsm<S, E, 4>` goes from 56 to 12 bytes and `fsm<S, E, 4, 2, 2>` from 100 to 16.
  The tables must outlive the machine. A temporary table no longer compiles (`{}` for a zero-length
  hook table still does), and clang warns about a returned machine that refers to a local table.
  Silent: a table that dies first through a reference passed along, or a table changed after
  construction, compiles as before; the machine now reads the table as it is at each dispatch. The
  constructor without hook tables no longer exists for a machine with hooks: it used to leave the hooks
  empty. The initial state's entry hook never runs: a machine starts in it.
- `event_dispatcher::listener_id` is opaque (#164): only the dispatcher makes a valid one, a
  default-constructed id is the invalid id (it was uninitialised), and ids compare with `==` / `!=`.
  Breaking, loudly: `id.value` and `listener_id{n}` no longer compile.
- `coro::scheduler::attach_protothread` and `try_attach_protothread` require a `noexcept` `run()` (#164).
  A `run()` that may throw no longer compiles. `run()` still returns true when done, and a class with a
  `bool run()` that does not derive from `coro::protothread` still attaches.
- `coro::scheduler::detach` and `is_attached` take the task by reference (#164). `detach(&task)` returned
  false, and left the task attached, for `struct T : other, stepper`. A task attached with
  `attach_stepper` or `attach_protothread` is now found by the object itself or by its `stepper` or
  `protothread` base; `attach_protothread` stores the `protothread` subobject, as `attach_stepper`
  stores the `stepper` one. The pointer forms are renamed `detach_raw(void*)` and
  `is_attached_raw(void*)`. Breaking, loudly: `detach(&task)` and `detach(pointer)` no longer compile.
  Not caught by the compiler: a task attached with `attach(&task, fn)` must be detached with
  `detach_raw(&task)`; `detach(task)` looks at the `stepper` or `protothread` subobject and returns false
  when that base is not the first one. A class derived from both `stepper` and `protothread` no longer
  compiles as a task.
- **Breaking (source):** `metl::monotonic_buffer` (including `monotonic_buffer<0>`) is no longer
  copyable or movable (#165), as `arena_allocator` and the pools already are. A copy duplicated the
  bytes, but every pointer already handed out still pointed into the source, so a `reset()` of one
  buffer left the other's objects untracked. Copying, assigning, or returning a named buffer now fails
  to compile; returning a temporary (`return monotonic_buffer<64>{};`) still compiles, since
  C++17 makes no copy or move there. Keep one buffer and pass it by reference.
- **Breaking (source):** `metl::atomic_ref<T>`'s `exchange`, `compare_exchange_weak`,
  `compare_exchange_strong` and `fetch_*` no longer compile when
  `std::atomic<T>::is_always_lock_free` is false (#166). They used to compile to
  `__atomic_*` library calls, which bare metal lacks or implements with a lock an
  ISR can deadlock against. On ARMv6-M (Cortex-M0/M0+) that is every `T`; on
  ARMv7-M an 8-byte `T`. `load` and `store` are unchanged.
- **Breaking (warning):** `atomic_ref::compare_exchange_weak` and
  `compare_exchange_strong` are `METL_NODISCARD`. A discarded result now warns.
- **Breaking:** the `metl/bit.hpp` functions (`popcount`, `countl_zero`, `bit_width`,
  ...) and `metl/endian.hpp`'s `byteswap`, `to_/from_little_endian` and
  `to_/from_big_endian` no longer take `bool`, `char`, `wchar_t`, `char16_t` or
  `char32_t` (#167), as `format`/`parse` already refuse them. `popcount(true)` and
  `byteswap(u'a')` compiled. Plain `char` is unsigned on ARM, so `popcount('a')`
  compiled there and not on x86. Cast to the integer type you mean, such as
  `std::uint16_t` for a UTF-16 code unit. `std::byteswap` still takes them. C++20's
  `char8_t` is still taken, as by `format`/`parse`.
- **Breaking:** `bitfield::insert`, `encode` and `encode_enum` no longer compile when
  they are constant-evaluated (`constexpr`, `constinit`, a template argument) with a
  value wider than the field (#167). `constexpr auto w = bitfield<4, 3>::insert(0, 9);`
  silently wrote field value 1 (word 16). At run time a too-wide value is still masked,
  with no check and no code-size cost, at every hardening level. A namespace-scope
  `const` (not `constexpr`) word with a too-wide initializer still compiles, but is then
  initialized at run time, masked, instead of at compile time; declare register
  constants `constexpr`. New `bitfield::fits(v)` tests a run-time value first.
- **Breaking:** `crc8`, `crc16` and `crc32` no longer take a `char*` or `const char*`
  (#167). The NUL scan read past an unterminated buffer. Give the length, through the
  new `constexpr` `crcN(const char* text, std::size_t length, params)` overload.
  `crcN(nullptr, 0)` still means the `const void*` overload.
- **Fixed:** a `char[N]`, string literals included, is checksummed up to its first NUL
  and never past N. A terminated array gives the same result as before
  (`crc32("123456789")` is still `cbf43926`); an unterminated one used to read past
  its end. This is text, not a buffer: a `char` array with a NUL inside stops there,
  so `crc32(frame)` and `crc32(frame, sizeof frame)` differ. Checksum binary data as a
  `span<const std::uint8_t>`. A `volatile char` array is not taken, as before.
- **Breaking:** `fnv1a_hash` no longer hashes a `char*` or `const char*` (#167), for
  the same reason. Hash a `span<const char>`, a `fixed_string` or a `char[N]`. A
  transparent lookup with a `char*` key no longer compiles.
- **Breaking:** `mmio_register`, `mmio_ptr`, `read_once` and `write_once` refuse a `T`
  wider than `std::uintptr_t` (#167). On a 32-bit core a 64-bit `T` or a `double` was
  two bus accesses (`ldrd` on Cortex-M4; two `ldr`, high word first, on Cortex-M0),
  so a latching 64-bit timer tore silently, against the header's one-access promise.
  Access the halves as two word registers.
- **Breaking (source):** `event_dispatcher`, `fsm`, `coro::stepper` and `coro::protothread` are neither copyable nor movable (#319). Something else holds each one's address, or each one holds delegates bound to its owner:
  - a copied `event_dispatcher` kept the listeners the source later unsubscribed, and its ids named unrelated listeners on the other copy;
  - a copied or moved `fsm` kept calling hooks bound to the original owner;
  - a moved task left the scheduler pointing at the old object (heap-use-after-free) and resumed twice from the same point.

  Code that copies or moves one, or a class holding one, no longer compiles; nothing changes silently. To migrate, construct the object where it is used (static storage, or a member of an object that does not move), and pass it by reference.
- `METL_ASSERT`, `METL_HARDEN` and `METL_PANIC` are expressions (`cond ? fail() : void()`) instead of
  `do { ... } while (false)` statements, so they can also appear where an expression is needed. Their behaviour, and the code they
  generate on Cortex-M, are unchanged. The reason is coverage: the constant `while (false)` read as an
  untaken branch on every check in lcov exports (#363).
- `span`'s `begin`, `end`, `cbegin`, `cend`, `rbegin`, `rend`, `crbegin` and `crend`, and `fixed_vector::as_span`, are now `METL_NODISCARD`, like every other observer (#545). Calling one as a statement does nothing, so a call that drops the result now warns; it is not an error unless you build with `-Werror`. Nothing else changes.
- **Breaking (source, rare):** `expected<T, E>` has std's converting constructor `template <class U = remove_cv_t<T>> expected(U&&)`, explicit exactly when `U` converts to `T` only explicitly (#561). It replaces the `expected(const T&)` and `expected(T&&)` pair. `return "abc";` now compiles for an `expected<fixed_string<8>, E>`, as does `return s;` from a `std::string` into `expected<std::string_view, E>`, and `expected<E2, G> e(1);` for an explicit `E2(int)`. As in std, it is never chosen for an `unexpected<G>` itself, the tags, the same `expected`, or an `expected<bool, E>` built from another `expected`. A class derived from `unexpected<G>` or from the `expected` is taken as the value, also as in std; before, it became the error or the copy. Measured with ARM GCC 14.2 at `-Os`: a probe of existing spellings is byte-identical on M0-M7; `return "abc";` is 12-24 bytes smaller than `return fixed_string<8>("abc");`, since the value is built in place. What else changes:
  - `std::is_convertible_v<const char*, expected<std::string, E>>` becomes true, so an overload set that relied on it not converting (an `f(...)` fallback, an `if constexpr` on the trait) can pick a different branch.
  - A narrowing conversion into the value now happens inside the header, as with `std::expected`. Examples: `expected<std::uint8_t, E> e = x;` for an `int x`, `= 300`, or `return x;`. With the header on a system include path (`-isystem`, the default for a `find_package` consumer), GCC's and Clang's `-Wconversion` warnings, GCC's `-Woverflow` and Clang's constant-conversion warning no longer fire for it: 3 warnings before, 0 after. With `-I` they point into `expected.hpp`. Convert at the call site (`static_cast<std::uint8_t>(x)`) where the narrowing matters.
  - `expected<T, E>` with `T` an `unexpected<G>`, `in_place_t` or `unexpect_t` (cv-qualified or not) no longer compiles, as std mandates. Such a `T` made the constructor ambiguous between value and error: `expected<unexpected<int>, int> e = u;` held the value before, and with the converting constructor it would silently have held the error instead.
- **Changed:** `expected` and `expected<void, E>` are `[[nodiscard]]` as classes (#561), so a call whose `expected` result is dropped, such as `write_register(v);` returning `expected<void, E>`, now warns on GCC and Clang. A warning, not an error, unless the build uses `-Werror`; write `(void)write_register(v);` to drop it on purpose. Returning an `expected` by reference does not warn. Clang also warns on a statement that only constructs a temporary `expected`; GCC does not.
- **Breaking (source):** `optional`'s converting constructor from a `U`, and `expected`'s (and `expected<void, E>`'s) constructors from `const unexpected<G>&` and `unexpected<G>&&`, are now explicit exactly when the conversion is, as in `std` (#561). `metl::optional<E> o = 1;`, `return 1;` from a function returning `optional<E>`, and passing `1` to an `optional<E>` parameter no longer compile when `E(int)` is explicit; they used to call it silently. Write `metl::optional<E> o(1);` or `return metl::optional<E>(1);`. Assignment goes the same way, as in `std`: `o = 1;` into an `optional<E>` and `e = metl::unexpected(3);` into an `expected<T, E>` no longer compile when `E(int)` is explicit; write `o = E(1);` or `o.emplace(1);`. A type whose conversion operator is explicit (`explicit operator int()`) no longer converts into an `optional<int>` either, by initialization or assignment. The same goes for `return metl::unexpected(3);` into an `expected<T, E>` whose `E(int)` is explicit. Conversions that are implicit (`optional<long> o = 1;`, a `const char*` into `optional<std::string_view>`) still compile. The two forms are SFINAE overloads in every standard, so the class has one definition under C++17 and C++20. Code that chose between overloads by whether such a conversion was implicit can now pick a different one; see the probe in the pull request.
- **Breaking (source):** `optional<T>` is copy-assignable only when `T` is copy-constructible and copy-assignable, and move-assignable only when `T` is move-constructible and move-assignable, as `std::optional` (#561). `optional<const int>` and an `optional` of a type with a deleted assignment used to be assignable by destroying the value and building a new one; `a = b;` and `a = 4;` on them no longer compile. Use `a.emplace(*b)`, or `a.reset()` then `emplace`. `expected<const T, E>` was already not assignable, so the two now agree. A struct holding an `optional<const T>` loses its defaulted assignment with it. No assignment that still compiles changes meaning, but the traits do: `std::is_copy_assignable_v` and `std::is_move_assignable_v` of such an `optional` become false. Code that branches on them takes its other path: `flat_map` and `flat_set` move such elements by destroying and constructing instead of assigning (same final contents), and `spsc_queue`, `mpmc_queue` and `fixed_priority_queue` now reject them with a `static_assert`.
- **Changed:** the default template argument of `optional<T>`'s converting constructor and value assignment is `std::remove_cv_t<T>` instead of `T`, as LWG 3886 changed `std::optional` and as `expected` has it (#561). A braced list for an `optional<const T>`, as in `optional<const M> o({1, 2});`, now builds an `M` and moves it in instead of copying it: 1 move, 0 copies, as libstdc++ does. Other spellings are unaffected.
- **Breaking (ABI):** a pre-release now opens its own ABI namespace: 2.0.0-alpha.3 puts everything in `metl::v2::alpha3_h<level>_noexc<0|1>_tabi<0|1>`, and a release, 2.0.0 included, will use the name without the `alpha3_` prefix (#717). Code still names `metl::fixed_vector`, so source is unaffected. An object built against one pre-release, such as a prebuilt SDK, now fails to link with an object built against another or against the release, and the undefined symbol names the pre-release. Before, the two linked and ran each other's code, because pre-releases change return types and a return type is not part of a mangled name. alpha.1 and alpha.2 were cut without a prefix, so their names are the release's: rebuild everything built against them.
- **Breaking:** `flat_map::value_type` and `static_unordered_map::value_type` hold a
  `const Key`, as `std::map`'s does. `it->key = k` compiled and broke the order or
  the bucket, so a later `find` missed the element (#722); it no longer compiles.
  `it->value = v`, structured bindings and `erase_if` predicates that take
  `value_type&` or `auto&` still work, but cannot write the key. `value_type` is no
  longer assignable, so code that copies elements out and assigns them back
  (`std::sort`, `std::swap` on elements) fails to compile.
- **Breaking:** the key type must be copy constructible. A move-only key, such as
  `std::unique_ptr`, compiled before and is now rejected by a `static_assert`:
  relocating an element copies its const key.
- **Changed:** elements are relocated by construct-then-destroy, so `flat_map`'s
  insert and erase, both maps' `swap` and move operations, and the unordered
  tombstone rebuild copy the key (`const Key&&` binds to the copy constructor).
  `std::move(it->key)` copies too, and leaves the element findable; before, it
  emptied the key in place and a later `find` missed it. For a trivially copyable
  key, such as an integer or `metl::fixed_string`, nothing else changes but the
  speed of `flat_map`'s insert shift: per element, 6 instructions instead of 10 on
  Cortex-M3, M4 and M7, and 12 instead of 11 on Cortex-M0 (ARM GCC 14, `-Os`,
  `u32` keys and values). For a key whose copy can throw, such as `std::string`:
  - the maps' move constructor, move assignment and `swap`, and `flat_map::erase`,
    are no longer `noexcept`, so `std::vector` of such maps copies them when it
    grows;
  - `flat_map` insert and erase can throw part-way through the shift, and then
    empty the map, as `std::flat_map` does;
  - `static_unordered_map` never reclaims its tombstones, so misses get slower
    under erase/insert churn (lookups stay bounded by the bucket count).
- **Changed:** `swap` no longer calls the elements' own `swap`; it relocates both
  elements through a temporary. The free `swap` overloads are declared when the
  mapped type is move constructible and the comparator (hasher, key comparison)
  is swappable, which is what member `swap` needs.
- **Breaking:** `flat_set` and `static_unordered_set` elements are read-only, as in
  `std::set`: `iterator` is now `const_iterator`, `nth()` returns `const Key&`, and
  `erase_if` hands its predicate a `const Key&`. Writing an element through an
  iterator (`*s.begin() = k`) compiled and broke the order or the bucket, so a later
  `find` missed it (#722). Such code no longer compiles: erase the element and
  insert the new key instead. A predicate that takes `Key&` must take `const Key&`
  or `auto&`.
- **Breaking (source):** `optional<T>` rejects `T` = `in_place_t` or `nullopt_t` (any cv), and
  `optional::or_else` requires its callable to return the same `optional` type, as `std::optional`
  mandates (#749). Both used to compile and give the wrong engagement: `transform` with a function
  returning `nullopt` gave an EMPTY `optional<nullopt_t>` although the source was engaged and the
  function ran, and on an empty `optional<optional<int>>` an `or_else` returning an empty
  `optional<int>` gave an ENGAGED outer optional. A fallback of another optional type, such as an
  `optional<int>` for an `optional<long>`, no longer compiles either; return `optional<long>` from
  it. Each of these now fails to compile; none changes meaning silently.
- `coro::stepper` keeps the last `step()` result instead of two flags (#780). `poll()` is 16-18 bytes smaller on Cortex-M; layout is unchanged. **Silently alters** a `step()` that returns a value outside `step_result` (for example `static_cast<step_result>(7)`): it used to mean "keep going" and now finishes the task, with `is_done()` true and `is_error()` false.
- `static_unordered_map` and `static_unordered_set`: `end()` and `find_iterator` no longer scan for an occupied slot when they build their iterator. The slot is already known: the found one, or the end. On Cortex-M (local ARM GCC 16.2, `-Os`), a loop over a whole table is 30 to 42 bytes smaller per use and `erase_if` is 12 to 20 bytes smaller. A full walk of a 16-slot table runs 18 to 30% fewer instructions (QEMU). Behaviour is unchanged.
- `contains` no longer goes through `find`. It tests the found index directly. On `flat_map` and `flat_set` this is 4 to 10 bytes smaller per call site, on GCC and clang alike. On the unordered containers it is 0 to 8 bytes smaller on GCC, except two of seven M0 cells, which are 4 bytes larger. On clang it is unchanged.

### Removed

- **Breaking (source):** `<metl/type_traits.hpp>` now declares only `metl::storage_for<T>` and `metl::remove_cvref_t<T>` (#561). The 49 other public names are removed: the aliases of `<type_traits>` (`metl::enable_if_t`, `metl::decay_t`, `metl::is_same_v`, `metl::conjunction`, ... use `std::` instead), `metl::aligned_storage_t<T>` (use `metl::storage_for<T>`; its signature never matched `std::aligned_storage_t<Len, Align>`), `metl::is_constructible_v<T>` and `metl::is_constructible_from_v<T, Args...>` (use `std::is_constructible_v<T, Args...>`; METL's took one argument), and `metl::is_detected`/`is_detected_v` (no std equivalent in C++17; copy the four-line detection idiom). Every old use fails to compile; none changes meaning, since each removed alias named the same std entity.
- **Breaking (source):** `metl::unexpected::value()` is removed (#561). It was a legacy alias of `error()`, which is the only accessor `std::unexpected` has. Replace `u.value()` with `u.error()`. Every old use fails to compile; none changes meaning. `make_unexpected` stays.

### Fixed

- `fixed_string` compared with a `char[N]` or `const char[N]` reads it up to its first NUL and never
  past N, as `fnv1a_hash` already hashed it (#726). A heterogeneous lookup with an unterminated
  fixed-width field key (`static_unordered_map<fixed_string<7>, V, N, fnv1a_hash, std::equal_to<>>`,
  `flat_map<..., std::less<>>`) read one past the array and could miss the key. A terminated array
  and a string literal compare as before.
- **Breaking (source):** the comparisons with C text now take exactly a `const char*`, a `char*` or
  a `char` array. A class that only converts to `const char*` no longer compares with a
  `fixed_string`; convert it explicitly. Comparing with `nullptr` or `0` no longer compiles; it
  tripped `METL_HARDEN` at run time before.
- **Breaking (source):** `new T[n]` and `delete[] p` on a `coro::stepper` or a type derived from it
  no longer compile, as the scalar `new T` and `delete p` already did not (#742). They went
  through the global `operator new[]` and `operator delete[]`, so a stepper could be put on the
  heap after all, and the image linked the heap the header says it keeps out. Placement
  `::new (p) T[n]` still works.
- A `coro::scheduler` round run from inside a task's poll (`run_once` called from a poll) leaves out
  every task whose poll is still running: the task that called it, and any task an outer round is
  polling (#743). It polled them again, entering a protothread's `run()` while its continuation
  was mid-update. A task that detached and attached itself before running the round is left out
  too. The nested round does not count those tasks in its result; the outer round polls them as
  usual. `deadline_scheduler` already never entered a task twice.
- `scope_exit`'s move constructor follows P0052, as its converting constructor already did (#744):
  it moves the callable only when that cannot throw, and copies it otherwise, so a throw leaves the
  source armed with its callable intact. It used to move regardless, and a throwing move left the
  source armed with a moved-from callable, which its destructor then ran. The move constructor is
  `noexcept` when the callable's move or copy is.
- **Breaking (source):** a `scope_exit` over a callable that can only be moved, by a move that can
  throw, has no move constructor, as in P0052: nothing could be built from it safely. A guard
  built in place (`auto g = make_scope_exit(...)`) is not moved and is unaffected.
- `arena_allocator::try_emplace`, `object_pool::try_emplace` and `handle_pool::try_emplace`: a
  constructor that resets or rewinds the arena, or clears the pool, no longer frees the object
  being built (#745). The arena handed its storage to the next allocation while it was live and
  never ran its destructor; the pools ran `~T()` on the half-built object and returned a pointer
  or handle to a free slot. A reset or rewind from the constructor now stops at the object being
  built, as one from a destructor does (#572), and `clear()` passes over it and ends every other
  object. While its constructor runs, an `object_pool` object is not yet `contains`-ed.
- `object_pool::clear`, `handle_pool::clear` and both pools' destructors destroy an object that a
  destructor emplaces while they run (#746). They made one pass, so an object emplaced into a slot
  the pass had already cleared survived `clear()` and was never destroyed when the pool itself was.
  The passes now repeat until one finds nothing live; a destructor that always emplaces another
  never lets them return, as with `fixed_vector::clear`.
- Assigning an `unexpected<G>` to an `expected<T, E>` always assigns the error, as for
  `std::expected` (#747). For a `T` built from anything (`std::any`, a type with a template
  constructor), a non-const lvalue `unexpected` or a `const` rvalue one picked the value assignment
  and left the expected holding a value. A `const` lvalue and a non-const rvalue were already right.
  **Silent change, towards correct:** such code now compiles the same and stores the error. A `T`
  that cannot be built from an `unexpected` is not affected.
- An `expected` switch that throws and cannot be undone stops at `METL_HARDEN` instead of throwing
  on with a destroyed member (#748). That is when the move that puts the old member back throws
  too (both `T` and `E` with a move that can throw, or a same-state `emplace` whose type's move
  throws twice), or when a non-movable member's constructor throws in a same-state `emplace`. The
  exception used to leave the expected holding neither member: its destructor stopped later at
  `METL_HARDEN`, or, with trivially destructible members, nothing stopped and `error()` with
  `METL_ASSERT` stripped read a destroyed object. A single throw is still undone as before.
  `std::expected` rejects these types at compile time instead; METL keeps accepting them, so
  `-fno-exceptions` builds, where none of this can happen, keep assignment and `emplace`.
- `flat_map` and `static_unordered_map`: `try_emplace`, `emplace`, `insert_or_assign` and `try_insert_or_assign`
  direct-initialize the mapped value of a new element, as their `std::is_constructible`
  constraint and `std::map` say (#750). They built it with braces, so a narrowing value
  (`flat_map<int, std::uint8_t, 4>::try_emplace(1, 5)`) failed to compile on clang and warned on
  GCC, and a mapped type with an `explicit` constructor passed the constraint and then failed
  inside the header. A narrowing value now draws a consumer's `-Wconversion`, as a narrowing key
  already did.
- `static_unordered_map` accepts a mapped type that can neither copy nor move (#751). Its
  tombstone rebuild was chosen at run time, so the code that moves elements was compiled for
  every mapped type; it is now left out at compile time, as the header already said, and such a
  map reuses tombstones without reclaiming them. `static_unordered_set` still needs a movable key:
  it converts the key into a local first (#178).
- `flat_set` move assignment is `noexcept` whenever the key's move constructor is (and the
  comparator's move assignment), as its move constructor and `flat_map`'s move assignment are
  (#752). It also required a nothrow move *assignment* of the key, which it never performs.
- `span`'s iterator-pair constructor accepts an end pointer that is less qualified than the element
  type, as `std::span` does: `span<const int>(p, p + 3)` with an `int* p`, and
  `span<const int>(v.begin(), v.end())` on a `fixed_vector<int>` (#753). It required exactly `T*`.
- **Breaking (source):** the pointer-and-count and iterator-pair constructors refuse a pointer to
  a derived class, as `std::span` does (#761). `span<Base>(derived_ptr, 3)` compiled and indexed by
  `sizeof(Base)` through `Derived` elements, so `s[1]` read the middle of `derived_ptr[0]`. The
  array, container and span constructors already refused it. Other conversions to `T*` (`nullptr`,
  a class with `operator T*`) still reach the count form.
- The four `expected<void, E>::transform` overloads are `constexpr`, as the other monadic
  operations already were, so they can run in a constant expression from C++20 (#754).
- `mmio_register` / `mmio_ptr` bit operations on a floating-point or pointer register now fail with
  the same static_assert as a `bool` register, naming the problem, instead of a raw operator error
  deep inside the header. Signed integer registers keep working (#754).
- `fixed_vector`'s `operator<=>` is no longer marked `constexpr`: it could never be evaluated in a
  constant expression. Calls at run time are unchanged (#754).
- Doc comments that no longer matched the code are corrected: `flat_map` / `flat_set` copy, move
  and swap costs, `expected` triviality and literal-type rules, `fixed_function` over-aligned or
  throwing-move callables and copy assignment, `versioned_handle` tags, `ring_buffer`
  `push_overwrite`, `fixed_vector` invalidation, `optional::emplace`, `fixed_priority_queue`
  clear-on-throw and the `irq_lock` core scope (#754).

## [2.0.0-alpha.2] - 2026-11-23

**Highlights.** The second 2.0 pre-release: triviality and layout. `optional`
and `expected` are trivially copyable when what they hold is, so those of at most
4 bytes return in a register on AAPCS. Empty comparators, hashers and key equalities take no room,
zero-capacity containers and pools keep no element, and `fsm` and `lookup_table`
drop libc++'s one-element padding of an empty table. A moved-from container is
now documented as valid but unspecified. Containers do not become trivially
copyable in 2.x: that changes how they are passed, so it waits for 3.0. 2.0 is
not final: alpha.3 changes the API vocabulary.

**Upgrading from 2.0.0-alpha.1.** Every change here is an ABI break, so rebuild
everything that shares a METL type with code built against alpha.1. The ABI
inline namespace does not change between pre-releases, so a mix links and then
passes `optional` and `expected` the wrong way. Source code is unaffected
except:

- A moved-from container may no longer be relied on to be empty. alpha.2 still
  empties it, but call `clear()` or assign to it before reading it.
- `flat_map`, `flat_set` and `fixed_priority_queue` with a `fixed_function`
  comparator are no longer nothrow move constructible, because the comparator
  is now copied on move and `fixed_function`'s copy may throw (#691).

### Changed

- **Breaking (ABI):** `expected<T, E>` and `expected<void, E>` now have trivial copy and move constructors, copy and move assignments and destructors whenever `T`'s and `E`'s are (#163). `expected<int, int>` is trivially copyable, so it can be `memcpy`'d, and copying it is a constant expression in C++17. On AAPCS, one of at most 4 bytes, such as `expected<std::uint8_t, std::uint8_t>`, returns in `r0` instead of through a hidden pointer; a larger one, such as `expected<int, int>`, still uses the pointer. On Cortex-M (local clang, `-Os`), a probe of eight functions dropped from 512 to 372 B on M0 and from 542 to 372 B on M4. Most of that is the copy assignment of `expected<std::uint32_t, std::uint8_t>`, which used to call two out-of-line helpers. A function that returns one by value grows by 8 to 14 B, because it packs the state and the value into `r0`. For a `T` or `E` with a user-provided copy, move or destructor the instructions are the same as before. When the members are trivially copyable, a copy no longer checks that the source is settled: that state is visible only to a member destructor, and trivial members have none. Rebuild everything that shares an `expected` with code built against alpha.1. Its copy and move operations are now ordinary `= default` members, and clang-tidy no longer needs a suppression for them (#621).
- **Breaking (ABI):** `optional<T>`'s copy and move constructors, copy and move assignments and destructor are each trivial when `T`'s are, as for `std::optional` (#163). `optional<int>` is now trivially copyable, so it can be `memcpy`'d, and a trivial copy is a constant expression. On AAPCS, one of at most 4 bytes, such as `optional<std::uint16_t>`, returns in `r0` instead of through a hidden pointer; a larger one, such as `optional<int>`, still uses the pointer. On Cortex-M (local clang, `-Os`) a caller of a function returning `optional<std::uint16_t>` shrinks from 32 to 20 B and copying eight `optional<std::uint32_t>` from 50 to 24 B on M0. For a `T` with a user-provided copy, move or destructor the instructions are the same. Code built against alpha.1 passes `optional<int>` the other way, so rebuild everything that shares one. `optional`'s copy and move operations are now ordinary `= default` members, and clang-tidy no longer needs a suppression for them (#621).
- `object_pool<T, N>` and `handle_pool<T, N, G>` are trivially destructible when `T` is (#271). A namespace-scope pool of such a `T` no longer registers a destructor through `__cxa_atexit`, and the image no longer carries `~object_pool()` or `~handle_pool()`: on Cortex-M (local clang, `-Os`), a file with one global of each dropped from 1502 to 1422 B of `.text` on M0 and from 1630 to 1538 B on M4. The code of every pool operation is the same instructions as before, and `sizeof` and `alignof` are unchanged. Both pools are neither copyable nor movable, so how they are passed does not change. For any other `T` the destructor still destroys every live object. `arena_allocator` stays non-trivial: its type does not say what it holds.
- A moved-from container is now documented as valid but unspecified, as std's containers are (#317). Before, the contract was "empty and usable". It covers `fixed_vector`, `fixed_deque`, `ring_buffer`, `fixed_queue`, `fixed_stack`, `fixed_priority_queue`, `flat_map`, `flat_set`, `static_unordered_map` and `static_unordered_set`. Call `clear()` or assign to the source before relying on what it holds.
  - The behaviour is unchanged: the source is still left empty, and its comparator, hasher and key equality still work (#691). Code that relies on the empty source should still clear it, because a later release may stop emptying it.
  - Every pointer, reference and iterator into the source is invalidated, as before. None carries over to the destination, unlike with `std::vector`.
  - `fixed_string` is unchanged: moving is copying, and the source keeps its contents.
- An empty comparator, hasher or key equality no longer takes room (#318). Each is held with a count in one member, as an empty base of that member, so it costs nothing. Before, it cost a byte plus padding. Host, 64-bit, the same with clang + libc++ and GCC 16 + libstdc++:
  - `flat_map<u8, u8, 8>` goes from 32 to 24 B, and `flat_map<u32, u32, 8>` from 80 to 72 B;
  - `flat_set<u8, 8>` goes from 24 to 16 B, and `flat_set<u32, 8>` from 48 to 40 B;
  - `fixed_priority_queue<u8, 8>` goes from 24 to 16 B, and `fixed_priority_queue<u32, 8>` from 48 to 40 B;
  - `static_unordered_map<u8, u8, 8>` goes from 64 to 56 B, and `static_unordered_set<u8, 8>` from 48 to 40 B;
  - `coro::deadline_scheduler<4>` goes from 160 to 152 B.

  A stateful or `final` functor is held as before. This changes the layout of each of these types, so it is an ABI break.
- `flat_set<T, 0>` goes from 16 to 8 B, and `flat_map<K, T, 0>` from 24 to 16 B: neither keeps storage for an element (#696). `flat_map` keeps an empty storage member, which costs a byte plus padding, because its nested `value_type` cannot be named in a base list.
- A zero-capacity container or allocator no longer keeps storage for one element (#696). A zero-length array is ill-formed, so these types used to allocate `Capacity == 0 ? 1 : Capacity` slots, and padding grew that further. Host, 64-bit, the same with clang + libc++ and GCC 16 + libstdc++:
  - `fixed_vector<int, 0>` goes from 16 to 8 B;
  - `fixed_stack<int, 0>` goes from 16 to 8 B;
  - `ring_buffer`, `fixed_deque` and `fixed_queue` `<int, 0>` go from 24 to 16 B;
  - `object_pool<int, 0>` goes from 24 to 1 B (an empty class);
  - `handle_pool<int, 0>` goes from 32 to 1 B;
  - `event_dispatcher<void(int), 0>` goes from 32 to 1 B;
  - `arena_allocator<0>` and `monotonic_buffer<0>` go from 16 (clang) or 32 (GCC) to 1 B.

  How each type gets there:
  - `fixed_vector` and the ring family now hold their storage as an empty-at-zero base.
  - The others have a `Capacity == 0` specialisation that behaves as the general type does when it is full and empty at once. Every allocation fails, and the same preconditions assert, including the always-on alignment check.

  Every `Capacity >= 1` layout and its code are unchanged: the layout probe gives the same result on main and on this change (local clang, thumbv6m and thumbv7em). **Breaking (ABI):** the layout of the zero-capacity instantiations changes.

### Fixed

- `expected`'s copy and move constructors no longer destroy a member that was never built when `T`'s or `E`'s copy or move constructor throws (#685). The base holding the state was complete before the member was built, so the exception ran its destructor on empty storage: one object built, three destroyed, after a failed copy and a failed move. This affected `expected<T, E>` in both states and `expected<void, E>`. Builds with `METL_NO_EXCEPTIONS` were not affected.
- Moving a `fixed_priority_queue`, `flat_map`, `flat_set`, `static_unordered_map` or `static_unordered_set` now copies its comparator, hasher and key equality instead of moving them, so the source stays usable (#691). With a stateful functor such as a `fixed_function`, the source's next insertion used to call the moved-from functor: `METL_ASSERT` failed, and at `METL_HARDENING_NONE` it called through a null pointer. A move-only functor is still moved. **Silently changes:** these moves are now `noexcept` exactly when the functor's copy is (its move, for a move-only one), so a functor with a throwing copy and a `noexcept` move makes the container's move throwing. That includes `fixed_function`, whose copy is not `noexcept`: a `flat_map`, `flat_set` or `fixed_priority_queue` with a `fixed_function` comparator is no longer nothrow move constructible. A `fixed_any_invocable` is move-only, so it is moved and those moves stay `noexcept`. The default functors copy without throwing, so their containers are unchanged.
- A `flat_map`, `flat_set` or `fixed_priority_queue` whose comparator is a `fixed_function` or `fixed_any_invocable` can now be asked whether it is copy or move constructible (#692). The trait used to be a compile error instead of a value: on clang for `is_copy_constructible` and `is_nothrow_move_constructible`, on GCC 16 for `is_nothrow_move_constructible` when it was the first trait asked. On clang, `fixed_vector` of such a container did not compile. Which callables `fixed_function` and `fixed_any_invocable` accept is unchanged.
- With libc++, a zero-length table in `fsm` or `lookup_table` no longer takes the room of one element (#696). `fsm`'s entry and exit hook tables default to zero entries, and libc++'s `std::array<T, 0>` reserves space for one `T`. So with libc++, an `fsm` without hooks carried two unused hooks. Host, clang + libc++:
  - `fsm<st, ev, 1>` goes from 80 to 40 B;
  - `fsm<st, ev, 0>` goes from 80 to 6 B;
  - `lookup_table<u32, u32, 0>` goes from 8 to 1 B.

  These are now the sizes libstdc++ already gave, so GCC builds and CI's ARM GCC layout probe are unchanged. Tables with entries are still `std::array`, with the same layout and code, and the constructors still take `std::array`. **Breaking (ABI, libc++ only):** the layout of these types changes there.

## [2.0.0-alpha.1] - 2026-11-06

**Highlights.** The first 2.0 pre-release: removals and the ABI. Everything
1.15.0 deprecated is gone. Every METL symbol now sits in an inline namespace
that names the version and the settings that change code, so mixing them across
a binary boundary fails to link instead of running the wrong checks. The
cache-line size is fixed per target, 8 on Cortex-M, which shrinks the lock-free
queues. 2.0 is not final: alpha.2 changes triviality and layout, alpha.3 the API
vocabulary, and either can break what alpha.1 ships.

**Upgrading from 1.15.0.** Build without deprecation warnings on 1.15.0 first:
every name 1.15.0 deprecated is removed here, and its replacement is in the
1.15.0 "Upgrading to 2.0.0" table. Then, loud changes first:

- Compile errors: the removed names and headers (below); defining
  `METL_ASSERT`, `METL_DASSERT`, `METL_HARDEN`, `METL_NODISCARD`,
  `METL_CACHELINE_SIZE` or `METL_CACHELINE_ALIGNED` yourself (`#error`);
  `<metl/version.hpp>` and `struct metl::version` (not deprecated in 1.15.0);
  forward declarations of METL types in `namespace metl`; `delete` or plain
  `new` of a `coro::stepper` subclass; `METL_DEPRECATED`; the CMake target
  `docs`, now `metl_docs`.
- Link errors: a prebuilt library and an application that share a METL type
  must agree on `METL_HARDENING` and on exceptions. Build both with the same
  settings.
- Asserts: `arena_allocator::allocate` and `monotonic_buffer::allocate` assert
  where they returned null. Use `try_allocate` to test for failure.

Silent changes, which compile and run differently:

- A build that does not set `METL_HARDENING` is FAST even without `NDEBUG`, so a
  Debug build loses the few `METL_DASSERT` checks. Pass `-DMETL_HARDENING=2` to
  keep them.
- `handle_pool` reuses freed slots oldest first. Code that expected the slot just
  freed back gets a different index.
- On Cortex-M, `spsc_queue`, `spsc_byte_ring` and `mpmc_queue` are smaller and
  aligned to 8, not 64. A ring that feeds DMA on a Cortex-M7 should name its
  line size: `spsc_byte_ring<N, 32>`.
- Under `add_subdirectory` or `FetchContent`, METL's tests and docs are no longer
  built.

### Added

- `METL_VERSION_MAJOR`, `METL_VERSION_MINOR` and `METL_VERSION_PATCH` in `<metl/config.hpp>`, for preprocessor tests such as `#if METL_VERSION_MAJOR >= 2` (#168). `metl::version_major`, `version_minor` and `version_patch` are defined from them.
- `spsc_byte_ring<Capacity, StorageAlignment>`: the second argument aligns the storage, to it or to `METL_CACHELINE_SIZE`, whichever is larger (#562). Cache maintenance for DMA works by line, and with `METL_CACHELINE_SIZE` now 8 on Cortex-M a Cortex-M7's 32-byte line could cover both the storage and an index. `spsc_byte_ring<512, 32>` keeps every line the storage covers free of the indices. The default lays the ring out as `METL_CACHELINE_SIZE` does.

### Changed

- `METL_BUILD_TESTS` and `METL_BUILD_DOCS` default to ON only when METL is the top-level CMake project (#168). Under `add_subdirectory` or `FetchContent` they are now OFF, so a consumer's build no longer compiles METL's tests or needs `Threads`. Pass `-DMETL_BUILD_TESTS=ON` to build them anyway.
- **Breaking:** the Doxygen target is renamed from `docs` to `metl_docs`, so it cannot collide with a consumer's own `docs` target (#168).
- **Breaking:** `METL_ASSERT`, `METL_DASSERT`, `METL_HARDEN` and `METL_NODISCARD` can no longer be predefined; a build that defines one before including METL stops with `#error` (#168). Predefined to a no-op, they removed METL's checks without a diagnostic: with `METL_ASSERT` and `METL_HARDEN` defined away, an over-capacity `push_back` on `fixed_vector<int, 1>` was silently dropped. Choose the check level with `METL_HARDENING`, and act on a failure with `metl::set_assert_handler`.
- **Breaking, silent:** the default `METL_HARDENING` level is FAST whether or not `NDEBUG` is defined (#168). It used to be DEBUG when `NDEBUG` was unset or `METL_DEBUG` was defined, so a Debug application and a Release SDK built from the same headers disagreed on the level, an ODR violation, by default alone. A build without an explicit level loses only the `METL_DASSERT` checks, in `versioned_handle`, `irq_lock`, `mpmc_queue` and `once_flag`; pass `-DMETL_HARDENING=2` (`METL_HARDENING_DEBUG`) to keep them. `METL_DEBUG` no longer has any effect.
- **Breaking (ABI):** every METL declaration now lives in `metl::v<major>::h<level>_noexc<0|1>_tabi<0|1>`, two inline namespaces whose names spell out the settings that change the code of an inline function: `METL_HARDENING`, `METL_NO_EXCEPTIONS` and whether `METL_INTRUSIVE_PTR_TRIVIAL_ABI` is in effect (#344). Code still writes `metl::fixed_vector`. Two translation units built with different settings now keep their own code instead of sharing whichever copy the linker saw first, which measured as a FAST check running without its check, or a NONE one aborting, depending on link order. A function that takes or returns a METL type across them, such as a prebuilt SDK built at another level, now fails to link, naming both configurations. The assert and panic handler slots stay outside the configuration's namespace, so one `set_assert_handler` call serves every configuration in a program. Code that forward-declares a METL type in `namespace metl` stops compiling; include the header instead.
- **Breaking:** `coro::stepper` declares a protected class-scope `operator delete`, so a class derived from it no longer links the global `operator delete`, and on newlib `malloc`, once its vtable is used (#548). `delete` through a `stepper*` or a derived pointer, and a plain `new` of a derived type (its `operator new` is deleted), no longer compile: keep steppers in static or automatic storage, a METL pool or arena, or storage you manage with `::new (p) T` (GCC rejects an unqualified placement `new (p) T` here). A derived class that defined its own `static void operator delete(void*) noexcept {}`, as 1.x documented, can drop it.
- **Breaking:** `METL_CACHELINE_SIZE` is a fixed value per target and can no longer be predefined; neither can `METL_CACHELINE_ALIGNED` (#562). Defining either before including METL is an `#error`, because it changed the layout of `spsc_queue`, `spsc_byte_ring` and `mpmc_queue` per translation unit. The value is now 8 on Cortex-M, which has no coherent multi-core cache to pad against, instead of 64, so `spsc_queue<std::uint32_t, 4>` and `spsc_byte_ring<16>` shrink from 192 B to 32 B and `mpmc_queue<std::uint32_t, 4>` from 192 B to 48 B, aligned to 8. On Apple arm64 it is 128, the line size Apple silicon reports, instead of 64. Other targets are unchanged.
- **Breaking, silent:** `handle_pool` reuses freed slots oldest first instead of last-freed first (#642). Steady churn of one object used to land every cycle on one slot, so a stale handle could alias a new object after 32768 cycles whatever the capacity; now the cycles walk every slot in turn, which takes `Capacity` times longer. Which slot `try_emplace` picks was never documented, but 1.x always gave back the slot just freed: code that relies on that, such as an index used as a table key that is expected to repeat, gets a different index now. Treat the index as opaque and keep the handle. Costs about 40-48 B of code on Cortex-M.
- **Breaking, same signature:** `arena_allocator::allocate` and `monotonic_buffer::allocate` now assert when the request does not fit, or is 0 bytes, as every other asserting form does (#662). They returned null before, so `if (!a.allocate(n))` no longer sees the failure: use `try_allocate`, which keeps returning null. 1.15.0 deprecated `allocate` so that every such call already warned.

### Removed

- **Breaking:** `METL_DEPRECATED` is removed (#168). METL no longer deprecates anything with it; write `[[deprecated("...")]]`.
- **Breaking:** `coro::task_slot`, the scheduler's record of an attached task, moves to `metl::detail` (#168). No public function takes or returns it.
- **Breaking:** `<metl/version.hpp>` and `struct metl::version` are removed (#168). They spelled the version a second time; use `metl::version_major`, `version_minor` and `version_patch`, from `<metl/config.hpp>`, or the new `METL_VERSION_*` macros, which every METL header defines. These were not deprecated in 1.15.0; the include or the name stops compiling.
- **Breaking:** `metl::variant` and `<metl/variant.hpp>` are removed (#635, #662), with `visit`, `get`, `get_if`, `holds_alternative`, `variant_size(_v)`, `variant_alternative(_t)` and `variant_npos`. Use `std::variant`, which every C++17 standard library METL supports provides. Under `-fno-exceptions`, `std::get` on the wrong alternative aborts without reaching METL's handlers: check `std::holds_alternative` or use `std::get_if` first (docs/CHOOSING.md). `in_place_type`, `in_place_index` and `monostate` stay in `<metl/in_place.hpp>`.
- **Breaking:** `static_allocator` is removed (#662). Use `monotonic_buffer` with `try_allocate_n<T>(count)` for typed, overflow-checked arrays, and `try_emplace` / `emplace` for single objects.
- **Breaking:** the `metl/exp/` forwarding headers are removed (#662, #520, #524, #527), and with them every `metl::exp` name. Use the promoted names and their own headers:
  - `<metl/exp/bitset.hpp>`, `metl::exp::bitset`: `metl::bitset` from `<metl/bitset.hpp>`.
  - `<metl/exp/intrusive_list.hpp>`, `metl::exp::intrusive_list` and `metl::exp::list_hook`: `metl::intrusive_list` and `metl::list_hook` from `<metl/intrusive_list.hpp>`.
  - `<metl/exp/intrusive_forward_list.hpp>`, `metl::exp::intrusive_forward_list` and `metl::exp::forward_list_hook`: `metl::intrusive_forward_list` and `metl::forward_list_hook` from `<metl/intrusive_forward_list.hpp>`.
  - `<metl/exp/once_flag.hpp>`, `metl::exp::once_flag` and `metl::exp::try_call_once`: `metl::once_flag` and `metl::try_call_once` from `<metl/once_flag.hpp>`.
- **Breaking:** the `<metl/compiler.hpp>` inline variables 1.15.0 deprecated are removed (#662, #168), since their initializers differ by compiler or standard, an ODR violation as soon as two translation units disagree. Test the macros instead:
  - `metl::compiler_id` and `metl::active_compiler`: `METL_COMPILER_CLANG`, `METL_COMPILER_GCC` or `METL_COMPILER_MSVC`.
  - `metl::cxx_standard`: `METL_CXX_STANDARD`.
  - `metl::is_clang`, `metl::is_gcc`, `metl::is_msvc`: `METL_COMPILER_CLANG`, `METL_COMPILER_GCC`, `METL_COMPILER_MSVC`.
  - `metl::has_nodiscard`, `metl::has_fallthrough`: `METL_HAS_CPP_ATTRIBUTE(nodiscard)`, `METL_HAS_CPP_ATTRIBUTE(fallthrough)`.
- **Breaking:** the unused or duplicate macros 1.15.0 deprecated are removed (#662, #168). A use now fails to compile, or, inside `#if`, reads as 0:
  - `METL_ALWAYS_INLINE`: `METL_FORCE_INLINE`.
  - `METL_LIKELY`, `METL_UNLIKELY`: `METL_PREDICT_TRUE`, `METL_PREDICT_FALSE`.
  - `METL_LIKELY_ATTR`, `METL_UNLIKELY_ATTR`: `[[likely]]`, `[[unlikely]]` where the standard has them.
  - `METL_NORETURN`, `METL_MAYBE_UNUSED`, `METL_FALLTHROUGH`: `[[noreturn]]`, `[[maybe_unused]]`, `[[fallthrough]]`.
  - `METL_ISR_SAFE`: write `noexcept`.
  - `METL_HAVE_INCLUDE`: `__has_include`.
  - `METL_COMPILER_CLANG_VERSION_{MAJOR,MINOR,PATCH}`: `__clang_major__`, `__clang_minor__`, `__clang_patchlevel__`.
  - `METL_COMPILER_GCC_VERSION_{MAJOR,MINOR,PATCH}`: `__GNUC__`, `__GNUC_MINOR__`, `__GNUC_PATCHLEVEL__`.
  - `METL_PREFETCH`: `__builtin_prefetch`.
  - `METL_ASSUME`: no replacement; nothing in METL used it.
- **Breaking:** the old spellings of the internal helper macros are removed (#662, #168): `METL_CONSTEXPR20` (write `constexpr` in C++20, or nothing), `METL_FORCE_INLINE_ATTR` (use `METL_FORCE_INLINE`), and `METL_FIXED_VECTOR_ASAN`, `METL_SCOPE_EXIT_CONCAT` and `METL_SCOPE_EXIT_CONCAT_INNER` (no replacement). They were never meant for user code; METL's own `METL_DETAIL_*` spellings are internal.
- **Breaking:** `static_message_queue` is removed (#662, #166). It was a single-threaded FIFO whose name promised RTOS IPC. Use `fixed_queue<T, N>`, or `guarded<fixed_queue<T, N>, irq_lock>` where an ISR shares it; that pair is constant-initialized in C++20. `try_pop(T& out)` becomes `if (!q.empty()) { out = std::move(q.front()); q.pop(); }`.
- **Breaking:** removed the names 1.15.0 deprecated (#662), each of which now fails to compile:
  - `fixed_string::try_pop_back`: write `if (!s.empty()) s.pop_back();`.
  - `static_unordered_map::find_iter` and `static_unordered_set::find_iter`: use `find_iterator` (since 2.0.0-alpha.3, `find`).
  - The positional `operator[]` and `at` of `flat_map`, `flat_set` and `lookup_table`: use `nth(i)`. `m[k]` on a `flat_map` no longer compiles, so it can no longer be read as a key lookup.
  - `scheduler::task_count` and `deadline_scheduler::task_count`: use `size()`.

## [1.15.0] - 2026-11-04

**Highlights.** The deprecation release before 2.0. Every name that 2.0 removes,
renames, or changes in meaning behind the same signature now warns at the point
of use and names its replacement, and the replacement already exists in 1.15.0.
Including a header never warns; only using a deprecated name does. Nothing is
removed and no behaviour changes.

**Upgrading from 1.14.0.** Code that uses a deprecated name builds as before
but now draws a `-Wdeprecated-declarations` warning (C4996 on MSVC), which
fails a build that treats warnings as errors. Move to the replacement listed
below, or turn the warning off with `-Wno-error=deprecated-declarations` while
you do. The deprecated macros warn only on clang 14 and later
(`-Wdeprecated-pragma`).

### Upgrading to 2.0.0

Each name below is removed or changed in 2.0. Its replacement is already in 1.15.0.

| Deprecated in 1.15.0 | Use instead | Issue |
|---|---|---|
| `arena_allocator::allocate`, `monotonic_buffer::allocate` (assert on failure in 2.0) | `try_allocate` | #165 |
| `static_allocator<T, N>` | `monotonic_buffer<N>::try_allocate_n<T>(count)`, `try_emplace<T>`, `reset()` | #165 |
| `metl::variant` and its free functions | `std::variant` | #635 |
| `static_message_queue<T, N>` | `guarded<fixed_queue<T, N>, irq_lock>` | #166 |
| `fixed_string::try_pop_back()` | `if (!s.empty()) s.pop_back();` | #161 |
| `static_unordered_map/set::find_iter` | `find_iterator` (since 2.0.0-alpha.3, `find`) | #162 |
| Positional `operator[]`/`at` on `flat_map`, `flat_set`, `lookup_table` | `nth(index)` | #162 |
| `coro::scheduler::task_count()`, `coro::deadline_scheduler::task_count()` | `size()` | #164 |
| `metl::exp::bitset`, `exp::intrusive_list`, `exp::list_hook`, `exp::intrusive_forward_list`, `exp::forward_list_hook`, `exp::once_flag`, and their `<metl/exp/...>` headers | the `metl::` name and its own header | #520, #524, #527 |
| `metl::compiler_id`, `active_compiler`, `cxx_standard`, `is_clang`, `is_gcc`, `is_msvc`, `has_nodiscard`, `has_fallthrough` | `METL_COMPILER_*`, `METL_CXX_STANDARD`, `METL_HAS_CPP_ATTRIBUTE` | #168 |
| `METL_ALWAYS_INLINE`, `METL_LIKELY`/`UNLIKELY` (and `_ATTR`), `METL_NORETURN`, `METL_MAYBE_UNUSED`, `METL_FALLTHROUGH`, `METL_ISR_SAFE`, `METL_HAVE_INCLUDE`, `METL_COMPILER_{CLANG,GCC}_VERSION_*`, `METL_ASSUME`, `METL_PREFETCH` | the standard attribute, `METL_FORCE_INLINE`, `METL_PREDICT_TRUE/FALSE`, or the compiler's own macro | #168 |
| `METL_CONSTEXPR20`, `METL_FIXED_VECTOR_ASAN`, `METL_SCOPE_EXIT_CONCAT[_INNER]`, `METL_FORCE_INLINE_ATTR` (internal) | nothing: they are `METL_DETAIL_*` now | #168 |

Three 2.0 changes cannot warn in 1.x, because the code that meets them keeps
its spelling:

- `fixed_vector::try_insert` and positional `try_emplace` return `bool` instead
  of an iterator. Comparing the result with `end()` stops compiling, which is
  the point. `if (v.try_insert(...))`, true even on failure today, starts being
  correct (#161).
- The default `METL_HARDENING` level becomes FAST whether or not `NDEBUG` is
  defined. A Debug build without an explicit level loses the three
  `METL_DASSERT` checks; set `METL_HARDENING_DEBUG` to keep them (#168).
- `handle_pool` hands out freed slots oldest first instead of last-freed first.
  Code that expects to get back the index it just freed gets a different one
  (#642).

### Added

- `arena_allocator::try_allocate` and `monotonic_buffer::try_allocate`: the raw allocation under the `try_` name it has in 2.0, null when it does not fit. `monotonic_buffer::try_allocate_n<T>(count)` allocates `count` objects' worth of storage with an overflow-safe size check, aligned for `T`; it takes over `static_allocator::try_allocate`, and the `_n` keeps a count from being read as bytes (#645).
- `coro::scheduler::size()` and `coro::deadline_scheduler::size()`, alongside their existing `empty()` and `capacity()`, and `lookup_table::nth(index)`, as on `flat_map` and `flat_set`: the replacements for the names deprecated by #645.

### Deprecated

- Deprecated for 2.0 (#645):
  - `arena_allocator::allocate` and `monotonic_buffer::allocate`: use `try_allocate`, which keeps today's behaviour. In 2.0, `allocate` asserts when the block does not fit, like every other asserting form, and `if (!a.allocate(n))` would keep compiling while no longer seeing the failure.
  - `static_allocator<T, N>`: use `monotonic_buffer<N>` with `try_allocate_n<T>(count)`, `try_emplace<T>(args...)` and `reset()`. It was a `monotonic_buffer` with a type attached.
- The internal helpers `METL_CONSTEXPR20`, `METL_FIXED_VECTOR_ASAN`, `METL_SCOPE_EXIT_CONCAT`, `METL_SCOPE_EXIT_CONCAT_INNER` and `METL_FORCE_INLINE_ATTR` are now spelled `METL_DETAIL_*` inside METL. The old names remain as aliases until 2.0 and warn on clang 14+ (#645, #168). They were never meant for user code; write `constexpr`, or `METL_FORCE_INLINE`.
- Deprecated for removal in 2.0 (#645, #168):
  - The `metl::exp` names of promoted types: `exp::bitset` (#527), `exp::intrusive_list`, `exp::list_hook`, `exp::intrusive_forward_list`, `exp::forward_list_hook` (#520) and `exp::once_flag` (#524). Each is now a deprecated alias of the `metl::` type, so `std::is_same` still holds. Use the `metl::` name and its own header. `exp::try_call_once` stays a plain using-declaration: a deprecated wrapper would make an unqualified call under `using namespace metl::exp` ambiguous with `metl::try_call_once`. The deprecated `exp::once_flag` it takes warns instead.
  - The `metl::` inline variables in `<metl/compiler.hpp>` (`compiler_id`, `active_compiler`, `cxx_standard`, `is_clang`, `is_gcc`, `is_msvc`, `has_nodiscard`, `has_fallthrough`). Their initializers differ by compiler or standard, an ODR violation as soon as two translation units disagree. Test the `METL_COMPILER_*` and `METL_CXX_STANDARD` macros instead.
  - Unused or duplicate macros: `METL_ALWAYS_INLINE` (use `METL_FORCE_INLINE`), `METL_LIKELY`/`METL_UNLIKELY` (use `METL_PREDICT_TRUE`/`_FALSE`), `METL_LIKELY_ATTR`/`METL_UNLIKELY_ATTR`, `METL_NORETURN`, `METL_MAYBE_UNUSED`, `METL_FALLTHROUGH` (use the standard attributes), `METL_ISR_SAFE` (write `noexcept`), `METL_HAVE_INCLUDE` (use `__has_include`), `METL_COMPILER_{CLANG,GCC}_VERSION_{MAJOR,MINOR,PATCH}` (use the compiler's own macros), `METL_ASSUME` and `METL_PREFETCH`. clang 14 and later warn at each use (`-Wdeprecated-pragma`); GCC and MSVC have no per-macro warning.
- Deprecated for removal in 2.0, each warning names its replacement (#645):
  - `fixed_string::try_pop_back()`: write `if (!s.empty()) s.pop_back();`.
  - `static_unordered_map::find_iter` and `static_unordered_set::find_iter`: use `find_iterator`.
  - Positional `operator[]` and `at` on `flat_map`, `flat_set` and `lookup_table`: use `nth(index)`. In 2.0, `m[k]` on an integral-keyed `flat_map` would otherwise keep compiling as a position lookup.
  - `coro::scheduler::task_count()` and `coro::deadline_scheduler::task_count()`: use `size()`. `deadline_scheduler` counts scheduled entries, so a task scheduled twice counts twice; the old name said tasks.
- Deprecated for removal in 2.0 (#645):
  - `metl::variant`: use `std::variant`, which every C++17 standard library METL supports provides. METL itself uses no `variant` (#635).
  - `static_message_queue<T, N>`: use `guarded<fixed_queue<T, N>, irq_lock>`. The queue is not concurrent on its own, and its `try_pop(T&)` broke SCOPE.md's R5 (#166).
  - Including either header draws no warning; only a use of the type does.

## [1.14.0] - 2026-11-04

**Highlights.** Preconditions that were documented but unchecked now stop the
program: dispatching from an `fsm` exit hook, rewinding an `arena_allocator` to an
invalidated mark, an element constructor that inserts into its own container and
then throws, and, at `METL_HARDENING_DEBUG`, using an `mpmc_queue` before its
constructor ran. `expected` of trivially destructible types is now trivially
destructible in C++17 as well, which shrinks every call site that returns one.

**Upgrading from 1.13.0.** No API is removed. Three things can change what
existing code sees: an unnamed `scope_exit` temporary now draws a clang warning
(an error under `-Werror`), which points at a guard that never guarded anything;
a `fixed_function` built from an empty `delegate` or `function_ref` is now empty;
and a `static_unordered_map` or `static_unordered_set` with keys wider than
`size_t` and the default hash iterates in a different order. Code that broke one
of the newly checked preconditions now stops at the check instead of corrupting
state.

### Added

- `mpmc_queue` at `METL_HARDENING_DEBUG`: a push or pop on a queue whose constructor has not run yet (a namespace-scope queue reached from an interrupt enabled by an earlier constructor) now stops at `METL_DASSERT`, for capacities above 2. Other hardening levels compile the check out. The queue is still initialized at run time, as documented (#290).

### Changed

- `expected<T, E>` and `expected<void, E>` are trivially destructible when `T` and `E` are, in every standard. They are then literal types in C++17 too, so a `constexpr` function can return one and `try_parse_*` runs at compile time in C++17. Each caller of a function returning such an `expected` drops the destructor's settled-state check, which could not fire for these types: half the code at a typical call site on Cortex-M. The type is still not trivially copyable, so it is passed and returned as before (#474).
- `ring_buffer` and `fixed_deque` with a capacity that is not a power of two no longer divide on every access: on Cortex-M0 each index computation called `__aeabi_uidivmod`. Capacities that are a power of two are unchanged (#644).
- `flat_map` and `flat_set` copy construction and copy assignment append the source's elements without comparing them (264 comparator calls for 64 elements before, 0 now), and `flat_map::insert_or_assign` searches once instead of twice. A stateful comparator sees fewer calls (#644).

### Fixed

- `fsm::dispatch` called from an exit hook now stops at a `METL_ASSERT`. It was a documented precondition that nothing checked: the state being left is still current inside the hook, so the same transition fired again and the recursion never ended (a stack overflow). Entry hooks and transition actions may still dispatch (#636).
- `arena_allocator::rewind` with an invalidated mark (one taken before a `reset` or a deeper `rewind`) now stops at a `METL_HARDEN`, at every hardening level. Before, it silently destroyed and released objects allocated below the mark. The precondition was documented; it is now checked (#637).
- `fixed_vector`, `fixed_deque`, `ring_buffer` and `static_message_queue`: an element constructor that inserts into its own container and then throws now stops at a `METL_HARDEN` (at every hardening level). Before, the slot whose constructor never finished stayed counted as live and was later destroyed, and the element the constructor inserted fell outside the live range. Inserting from a constructor, or throwing from one, still works on its own (#638).
- A `fixed_function` or `fixed_any_invocable` built or assigned from an empty `delegate` or `function_ref` is now empty, as it already was from an empty `fixed_function`. It used to report a target (`has_value()` true) and assert when called. Code that tested `if (f)` after such a conversion now takes the empty branch (#639).
- `scope_exit` is now `[[nodiscard]]`. An unnamed `metl::scope_exit(...);` is a temporary that runs its callable at once, not at the end of the scope; clang now warns about it. GCC does not warn in C++17. Code that names its guard is unaffected (#640).
- `static_unordered_map` and `static_unordered_set` with the default `std::hash` no longer lose the high word of a key wider than `size_t`. On a 32-bit target with libstdc++, `std::hash<std::uint64_t>` is a cast that keeps only the low 32 bits, so 64-bit keys differing only in the high word (IDs, timestamps) collided and lookups scanned the table. The containers now fold the high word in for that case. Iteration order of such tables changes; it was never specified (#643).

## [1.13.0] - 2026-11-03

**Highlights.** Constant initialization under C++20, without costing C++17. A
`handle_pool` can now be constant-initialized on request: `handle_pool(constant_init)`
builds the empty pool during constant evaluation, at the price of `sizeof` bytes of
flash, so a pool an early interrupt reaches is ready before `main()`. And a local
`arena_allocator` or `monotonic_buffer` no longer zeroes its whole buffer on every
construction under C++20. C++17 code is unchanged by both.

**Upgrading from 1.12.0.** No code stops compiling; one constructor is added. One
observable difference: under C++20, a block from a local `arena_allocator` or
`monotonic_buffer` no longer happens to read as zeros before it is written. Both
have always documented `allocate` as returning uninitialized memory (#628).

### Added

- `handle_pool(handle_pool::constant_init)`, since C++20: builds the same empty pool as the default constructor during constant evaluation, so a namespace-scope pool declared `constinit` is ready before any code runs, including an interrupt enabled by another file's constructor. Such a pool is stored in `.data` and takes `sizeof` bytes of flash, because the empty free list is not all-zero; the default constructor, which keeps the pool in `.bss`, and every operation's code are unchanged, and C++17 is unaffected (#408).

### Changed

- Under C++20, a local `arena_allocator` or `monotonic_buffer` no longer zeroes its whole buffer on construction. It was a `memset` or `bzero` of `Capacity` bytes on every construction, there only so that a namespace-scope instance could be constant-initialized. The buffer is now cleared only during constant evaluation, as the containers' is, so a namespace-scope instance is still constant-initialized (checked at 256 KiB on GCC and clang) and `sizeof` is unchanged. C++17 keeps the zeroing, which it needs in order to be constant-initialized, and its code is unchanged (#628).

## [1.12.0] - 2026-11-03

**Highlights.** The rest of the audit. Copy, move and swap traits now follow the
element for every container and vocabulary type, so a `std::optional` of a
container of non-movable elements reports "not copyable" instead of failing to
compile. `atomic_ref` load and store stay inline on Cortex-M0 under Clang, the
`register_access` barriers order device memory, and a namespace-scope container
of any size is constant-initialized under C++20.

**Upgrading from 1.11.1.** Two changes can stop code compiling, and each turns
something that could not work into an error. `fixed_function<Sig, 0>` and
`fixed_any_invocable<Sig, 0>` fail with a `static_assert`: no target fits in no
storage (#592). And a trait that asked whether a container or `optional`,
`expected` or `variant` of a non-copyable or non-movable element can be copied or
moved now answers false (#601); the copy or move itself never compiled.

### Changed

- `docs/SCOPE.md` I2 states that the library originates no exception and rethrows a user's to keep a container valid, and names the job that covers those paths (#590).
- `docs/SCOPE.md` R2 records `try_call_once` as a `try_` form for a failure other than capacity: the initializer running in another context (#591).
- Cleanups from the audit (#592): `flat_map` and `static_unordered_map` accept a narrowing key the way `flat_set` and `static_unordered_set` do, converting it with `()` instead of `{}`, so a run-time `long` key no longer fails to compile on clang (a narrowing mapped value is still rejected: the entry is an aggregate). `fixed_function<Sig, 0>` and `fixed_any_invocable<Sig, 0>` fail with a named `static_assert`. `<metl/endian.hpp>` includes `<cstddef>` for `std::size_t`. The unused `METL_PT_yielded__` local is gone from `METL_PT_BEGIN`, and two unreachable `Capacity == 0` arms from `static_message_queue`.

### Fixed

- `atomic_ref<T>::load` and `store` for a `T` of 4 bytes or fewer on ARMv6-M (Cortex-M0, M0+) are a plain aligned access with DMB barriers on every compiler. Clang called `__atomic_load_4` and `__atomic_store_4` there, which bare metal does not provide or implements with a lock, although `docs/CHOOSING.md` offers them for a flag an ISR shares. GCC's code is unchanged (#585).
- `barrier_full`, `barrier_acquire` and `barrier_release` order device accesses on RISC-V and ARM, as their MMIO and DMA documentation says. They were `std::atomic_thread_fence`, which orders only memory shared between threads: on RISC-V `fence rw,rw` leaves out the device I/O sets, and on ARM `dmb ish` covers only the inner-shareable domain. They are now `fence iorw,iorw` / `fence ir,iorw` / `fence iorw,ow` on RISC-V and `dmb sy` (`dmb ld` for acquire on AArch64) on ARM, the same size; other targets are unchanged (#586).
- Every container, `optional`, `expected` and `variant` declares its copy and move operations only when its element (and comparator, hasher or key-equal) allows them, so `std::is_copy_constructible_v`, `std::is_move_constructible_v`, the assignment traits and `std::is_swappable_v` follow the element, as for `std::array` and `std::optional`. They were true for any element, and code that asks them, such as a `std::optional` of a container of non-movable elements, got a hard error instead of `false`. Layout is unchanged, and so is the code of every operation; the one change on a Cortex-M probe is 4 bytes in `fixed_vector::operator[]`, whose assertion line number grew past what a 16-bit immediate holds (#601).
- A namespace-scope container is constant-initialized at any size under C++20. The containers zeroed their storage one byte or one slot per loop iteration during constant evaluation, and past the compiler's limit (GCC 262144 iterations, Clang about a million steps) a container larger than about 256 KiB fell back to dynamic initialization without a diagnostic. The storage is now cleared in one assignment; measured to 4 MiB on both compilers, with layout and run-time code unchanged (#613).

## [1.11.1] - 2026-11-03

**Highlights.** Fixes from a whole-repository audit, no new API. Most matter only at
`METL_HARDENING_NONE`, where `static_unordered_map`, `static_unordered_set`,
`flat_map` and `flat_set` could go past `Capacity` or hand back another key's
element; those checks now run at every level. A nested `arena_allocator` rewind
no longer frees the object being destroyed, and `swap` is `noexcept` only when
the element's own swap is.

**Upgrading from 1.11.0.** One change can stop code compiling, and it turns a
silent bug into an error: `set_bits`, `clear_bits` and `modify` on an `mmio`
register of a `bool`-backed enum, where `clear_bits` left the bit set (#576). `std::is_swappable_v` now reports false for a container or
vocabulary type whose element is not swappable (#577, #600); calling that `swap`
never compiled.

### Changed

- `intrusive_ref_counter` no longer suggests an object pool as storage: the last release runs `~T()` and nothing else, so an `object_pool`, `handle_pool` or `arena_allocator::try_emplace` object was destroyed a second time when its owner freed it. The header now names the storage that is safe (#573).
- Documentation corrected against the code (#584): the `static_unordered_map` memory figures after #504, `variant::emplace`'s abort covers only an argument stored inside the variant, `expected`'s monadic operations are constant-evaluable since C++20, `handle_pool` against `object_pool` (both O(1); new measurements), the 16-bit generation repeats after 32768 recycles, and progress notes now name `T`'s own costs. New example: `examples/tick_extender.cpp`.

### Fixed

- `coro::scheduler::try_attach` and `coro::deadline_scheduler::try_schedule` reject a null poll function at every hardening level. It was stored and later called, a jump to address 0 (#570).
- `irq_lock` states that it needs privileged execution: unprivileged code executes `CPSID` as a no-op, so the lock masks nothing. At `METL_HARDENING_DEBUG`, `lock()` now asserts when that happens (#571).
- `arena_allocator`: a `rewind` or `reset` called from a destructor that the arena is running stops at that object. It used to release the object's storage, so the destructor's next allocation overlapped the object, and it destroyed the objects below it. They are now destroyed by the enclosing walk, after the destructor returns (#572).
- `fixed_priority_queue` value-initializes its comparator when the queue is default-initialized, as `flat_map` and `flat_set` do. A stateful comparator was left indeterminate (#574).
- `mpmc_queue::try_emplace` without exceptions builds the element in the claimed slot, so a full queue no longer moves from the arguments. With exceptions on and a constructor that can throw, it still builds first, to keep a claimed slot from staying unpublished; SCOPE.md R1 now records that exception (#575).
- `mmio_register` and `mmio_ptr` reject `set_bits`, `clear_bits` and `modify` on an enum whose underlying type is `bool`, as they already did on `bool`. `clear_bits` compiled there and left the register at 1. Such code now fails to compile with the same message (#576).
- `fixed_vector::swap` is `noexcept` only when the element swap is, and so are `fixed_stack::swap` and `fixed_priority_queue::swap`, which build on it. An element swap that threw terminated the program. The free `swap` is declared only for a swappable element, as in the other containers (#577).
- `fixed_function` and `fixed_any_invocable` built from `nullptr` are constant-initialized, as the default-constructed ones are. `constinit fixed_function<void()> f{nullptr};` did not compile (#578).
- `static_unordered_map` and `static_unordered_set` refuse a new key past `Capacity` at every hardening level: `emplace` and `operator[]` check with `METL_HARDEN`. At `METL_HARDENING_NONE` the check was stripped, so `size()` passed `Capacity` and `full()` answered false. Level 0 grows by about 32 bytes of code per call site; the default level is unchanged (#579).
- `flat_map::emplace`, `flat_map::insert_or_assign` and `flat_set::emplace` refuse a new key into a full container at every hardening level. At `METL_HARDENING_NONE`, a key below the others got back a reference to another key's element. The guard only covered the one-past-the-end case (#580).
- `fixed_vector::begin`, `end`, `cbegin` and `cend` are no longer `constexpr`. They reach storage through a `reinterpret_cast`, so no call could ever be constant-evaluated, and a `constexpr` function like that is ill-formed, no diagnostic required. Code that compiled before still compiles (#581).
- `optional`, `unexpected` and `expected` (both forms) make `swap` `noexcept` only when the value's and error's own `swap` is. A `swap` that threw terminated the program. Their free `swap`s are declared only for swappable types, as the containers' are (#600).

## [1.11.0] - 2026-11-02

**Highlights.** A small release: no new API, and nothing here changes correct
code. `mmio_ptr(volatile T*)` now checks alignment, as the integer-address
constructor already did. A malformed lock policy gets a message that names the
problem. The container headers and `docs/CHOOSING.md` now state what moving, copying
and swapping leave behind. The other items in this milestone's issues had no caller,
so they were closed without code.

### Changed

- `scoped_lock` and `guarded` name the problem when a lock policy lacks a `state_type` or static `lock()` and `unlock(state_type)`. Such a policy never compiled (#557).
- `docs/CHOOSING.md` now says what copy, move and swap do to pointers and iterators, and each container header states what moving leaves behind (#559).

### Fixed

- `mmio_ptr(volatile T*)` checks alignment at every hardening level, as the integer-address constructor does. A pointer known only at run time costs about 44 to 46 bytes of `.text` per call site under local clang at `-Os`; an address known at compile time costs nothing (#558).

## [1.10.0] - 2026-11-01

**Highlights.** This release adds what the 2.0.0 issues marked as safe for any
release, and breaks nothing. The R1 forms that were missing now exist, so new code
can already call the asserting or `try_` name that 2.0.0 will keep.
`METL_ASSERT_STRINGS=0` drops the text of failed checks from flash. The heap and
exception audit now covers 57 of the 66 public headers, up from 14, and a new check
holds type layouts steady across minor and patch releases.

### Known issue

The wider audit found that a class derived from `coro::stepper` links the global
`operator delete`, and on newlib `malloc`, once its vtable is used. This is not new
in 1.10.0. In an image that must have no heap, define
`static void operator delete(void*) noexcept {}` in the derived class. The library
fix changes what existing code does, so it waits for 2.0.0 (#548).

### Added

- `coro::scheduler` gains the asserting `attach`, `attach_stepper` and `attach_protothread`, `event_dispatcher` gains `try_subscribe`, and `ring_buffer` gains `push_back` (#534). Existing calls behave as before. `event_dispatcher::subscribe` becomes the asserting form in 2.0.0, so new code that handles "full" should call `try_subscribe` (#155).
- `METL_ASSERT_STRINGS=0` drops the expression and file text of failed checks from flash. On the invariant probe it saves about 720 bytes on Cortex-M0 and 824 on Cortex-M4 under local clang. Handlers receive empty strings, never null, and the line number stays (#540).
- The CRC headers state how to checksum a message in parts: `initial = previous ^ final_xor`, with a test at every split. SCOPE.md R2 records that `try_parse_*` uses the `try_` name for malformed input (#541).

### Changed

- `empty()`, `full()` and `size()` are `constexpr` on `fixed_deque`, `fixed_queue`, `fixed_stack` and `fixed_priority_queue`, as they are on `ring_buffer` and `fixed_vector`. `fixed_priority_queue.hpp` now has a progress-guarantee table, and its default constructor is `constexpr`, `noexcept` when `Compare`'s is. `span::operator[]` is `METL_NODISCARD`, so a `-Werror` build fails on a call that drops the result. An unused internal helper is gone from `span.hpp`. (#537)

### Fixed

- `coro::stepper` documents that a derived class links the global `operator delete`, and on newlib `malloc`, unless it defines its own. The library fix waits for 2.0.0 (#548).

## [1.9.0] - 2026-10-31

**Highlights.** This release empties the experimental tier. The intrusive lists,
`once_flag` / `try_call_once` and `bitset` are now Tier 0, covered by the 1.x
promise and included by `<metl/metl.hpp>`. Their `metl/exp/` headers keep the old
names working until 2.0.0.

### Upgrading from 1.8.0

No change is needed for code that names `metl::` types explicitly, and the
`metl::exp::` names still work and are the same types.

`<metl/metl.hpp>` now declares `metl::bitset` and `metl::once_flag`. A file with
both `using namespace std;` and `using namespace metl;` that names an unqualified
`bitset` or `once_flag` becomes ambiguous and stops compiling. Qualify the name.

### Added

- `metl::intrusive_list` and `metl::intrusive_forward_list` (`<metl/intrusive_list.hpp>`, `<metl/intrusive_forward_list.hpp>`) are now Tier 0, covered by the 1.x promise and included by `<metl/metl.hpp>` (#337). The `metl/exp/` headers and the `metl::exp::` names still work and are the same types; they are removed in 2.0.0 (#520).
- `metl::once_flag` and `metl::try_call_once` (`<metl/once_flag.hpp>`) are now Tier 0, covered by the 1.x promise and included by `<metl/metl.hpp>` (#486). `examples/lazy_driver.cpp` shows the case they are for: a driver built on first use that its own interrupt can reach before that use finishes. The `metl/exp/once_flag.hpp` header and the `metl::exp::` names still work and are the same; they are removed in 2.0.0 (#524).
- `metl::bitset` (`<metl/bitset.hpp>`) is now Tier 0, covered by the 1.x promise and included by `<metl/metl.hpp>` (#506). Its contract now states `find_next_set`, including that any `from >= N` returns `N` (#525). The `metl/exp/bitset.hpp` header and the `metl::exp::bitset` name still work and are the same; they are removed in 2.0.0 (#527).

## [1.8.0] - 2026-10-24

**Highlights.** This release settles the experimental tier. Three stable
containers use less RAM: `handle_pool` keeps no occupancy flags, and
`object_pool` and the unordered containers keep their per-slot state in bits, on
the word-wide bit operations that `metl::exp::bitset` was added to measure.
`object_pool` now takes a slot in constant time. `metl::exp::once_flag` and
`metl::exp::try_call_once` are added to run an initializer once, safely against
an interrupt that arrives while it runs. The intrusive lists stay in Tier 2 for
this release. Their observers are now `[[nodiscard]]`, and a check keeps every
observer that way. The promotion reviews of `exp::bitset` and the intrusive
lists move to 1.9.0 (#506, #337).

### Upgrading from 1.7.0

No source change is needed, but two stable containers behave differently:

- `metl::handle_pool` issues generations in steps of 2, so a slot's handles
  repeat after 32768 cycles instead of 65535 with the default 16-bit counter.
  Code that needs the old margin can use a 32-bit `GenT`.
- `metl::object_pool` reuses the slot freed last, before any never-used slot,
  where it used to take the lowest free index. Code that relied on the order
  in which slots are handed out must stop doing so; the order was never
  documented.

### Added

- **`metl::exp::once_flag` and `metl::exp::try_call_once` (#486).** Tier 2,
  `<metl/exp/once_flag.hpp>`. They run an initializer once without waiting,
  and without holding the lock around it. A caller that finds it running in
  another context, an interrupt that preempted it or the initializer calling
  itself, gets `false` instead of re-entering it. The state change takes a
  `Lock` policy, `irq_lock` by default, so it works on ARMv6-M, which has no
  compare-exchange. It answers the function-local static that an interrupt
  enters mid-construction, which QEMU shows constructed twice under
  `-fno-threadsafe-statics` and trapping in `__cxa_guard_acquire` otherwise.

### Changed

- **`metl::handle_pool` is smaller (#336).** It keeps neither a per-slot
  occupancy flag nor a separate free list: a slot's generation is odd while it
  is live and even while it is free, and a free slot keeps its free-list link
  in the object's own storage. `sizeof(handle_pool<std::uint32_t, 64>)` drops
  from 592 to 400 bytes on x86-64, and the ARM size gate's probe from 24,304 to
  23,920 bytes of RAM. `generation_of()` keeps its meaning: the generation of
  the slot's current or next handle, 1 for a slot never used, never 0.
  **Behaviour change:** issued generations step by 2, so a slot cycles through
  half as many before they repeat: 32768 instead of 65535 with the default
  16-bit counter. Where that margin matters, a 32-bit `GenT` gives 2^31
  cycles, and `handle_pool<std::uint32_t, 64, std::uint32_t>` is then 528
  bytes, still below 1.7.0's 592 with the 16-bit counter.
- **`metl::object_pool` takes a slot in constant time (#336).** It takes a slot
  from a free list kept in the freed slots' own bytes, and marks live slots
  with one bit each instead of a byte. **Behaviour change:** a freed slot is
  now reused before a never-used one, last freed first; the pool used to take
  the lowest free index. A slot of a `T` smaller than the link (1 byte up to
  255 slots, 2 up to 65535) grows to the link's size.
- **The unordered containers keep a bucket's state in two bits (#336, #505).**
  `metl::static_unordered_set` and `metl::static_unordered_map` keep a bucket's
  state (empty, occupied, tombstone) in two bits instead of a byte, and iterate
  a 32-bucket word at a time. A rebuild writes only the bits that change, which
  brings insert/erase churn back near the one-byte layout.
- **The intrusive lists' observers are `[[nodiscard]]` (#337).**
  `metl::exp::intrusive_list`, `metl::exp::intrusive_forward_list` and their
  hooks mark `empty()`, `size()`, `front()`, `back()`, the iterator accessors
  and `is_linked()` `METL_NODISCARD`, as the Tier 0 containers do. Calling one
  as a statement now warns. This is done before the lists are considered for
  promotion, which would freeze their API.

## [1.7.0] - 2026-10-22

**Highlights.** This release adds two experimental intrusive lists, for objects
that live outside METL storage: static driver descriptors, timers embedded in
the structures that use them. `metl::exp::intrusive_forward_list` and
`metl::exp::intrusive_list` link the caller's objects without allocating or
copying, through a hook that records the list it is in, so the misuses an
unchecked intrusive list allows stop the program at every hardening level
instead. Two new examples show the cases a handle cannot serve. Both lists are
in Tier 2 (`metl/exp/`), outside the Semantic Versioning promise, and their
promotion is reconsidered for 1.8.0 (#337).

### Upgrading from 1.6.0

No code change is needed. The only change to a stable header is the version
constants in `<metl/config.hpp>`, and a comment in `<metl/coro/scheduler.hpp>`.

### Added

- **`metl::exp::intrusive_forward_list<T, Tag>` (#337).** A singly linked list
  of objects the caller owns, such as static driver descriptors, linked through
  a `forward_list_hook<Tag>` base without allocating or copying. The hook
  records the list it is in, so three misuses stop the program at every
  hardening level: destroying an element while it is linked, linking it while
  it is already linked, and erasing it through a list it is not in. Storage
  reused without the element's destructor running cannot be checked and is
  stated as the contract.
- **`metl::exp::intrusive_list<T, Tag>` (#337).** A doubly linked list on the
  same hook design. Any element unlinks in O(1), as a cancelled timer needs, for
  one pointer more per hook. The same misuses stop the program, and so does
  erasing `end()`. `splice(pos, other, it)` moves one element, within a list or
  from another, in O(1) without unlinking it, as `std::list::splice` does, and
  checks its positions like `insert` and `erase`. Both lists are
  constant-initialized, so a static initializer in another translation unit can
  link into one.
- **Two examples (#337).** `examples/driver_registry.cpp`: drivers in their own
  translation units register themselves into a list, with a registrar that
  unlinks its driver at exit. `examples/armed_timers.cpp`: a timer in an
  all-timers list and an armed list at once, cancelled in O(1).

### Changed

- **"Bounded by the caller" is defined (#489).** `docs/SCOPE.md` section 1 now
  states what a progress guarantee means when the bound is something the caller
  supplies -- a NUL-terminated string, an input span, a round limit, the
  elements it linked -- and that the caller owns that bound.

### Fixed

- **`coro::scheduler`'s progress table (#485).** clang-format had folded it
  into one paragraph; it is a table again, and it states that `run_once`'s own
  work is O(n^2) in the tasks attached, with the cost measured on Cortex-M.
- **`exp::intrusive_forward_list`'s documentation (#480, #482).** It now says
  that the n of `erase(t)` and `clear` is the number of elements the caller
  links, not a capacity, and documents the static-at-exit hazard and its remedy,
  as `exp::intrusive_list`'s already did.

## [1.6.0] - 2026-10-21

**Highlights.** This release moves `parse` to build time. Since C++20,
`expected` is a literal type, so `try_parse_uint`, `try_parse_int`,
`try_parse_hex` and the asserting `parse_*` run in a constant expression: a
table of text is parsed when the program is built, and a bad entry fails the
build. C++17 is unchanged. Five defensive branches that no caller can take
were removed. Linux, macOS and Windows are now stated as supported development
hosts.

### Upgrading from 1.5.0

No code change is needed. Code that calls `metl::detail` directly, which is not
public API, may need one: `detail::fold_hex` no longer takes a `limit_tail`
argument (#461).

### Added

- **`expected` and the parsers are constant-evaluable since C++20 (#430).** A
  constant expression can create an `expected`, read it through its observers
  (`has_value`, `operator*`, `operator->`, `value`, `error`, `value_or`,
  `error_or`) and destroy it. So `try_parse_uint`, `try_parse_int`,
  `try_parse_hex` and the asserting `parse_*` run at compile time, and a table
  of text is parsed at build time; a bad entry fails the build. C++17 is
  unchanged: no destructor can be `constexpr` there.

### Changed

- **Linux, macOS and Windows are supported development hosts (#462).** A change
  that breaks the build or a test on any of them is a bug. `docs/SCOPE.md`
  lists what only each host checks.

## [1.5.0] - 2026-10-20

**Highlights.** This release is about test coverage. The library's code is
unchanged from 1.4.0. New tests run the paths that no test reached before:
rvalue accessors, error paths, rollbacks after a throwing move, and
out-of-range erase positions in `flat_map` and `flat_set`. Line coverage of
`include/metl` rose from 91.67% to 93.68%, and branch coverage from 84.83% to
87.67%. Every line still missed now has a recorded reason, and CI keeps it
that way. A release is now verified again on the tagged commit before it
publishes.

### Upgrading from 1.4.0

No code change is needed. The only header change is the version constants in
`<metl/config.hpp>`.

### Added

- **Every missed line has a reason (#418).** A line of `include/metl` that
  never runs, or runs with a branch never taken, is either tested or listed in
  `tools/coverage_records.txt` with the reason no test can reach it: 160
  lines, of which 95 run only at compile time, 60 are unreachable, 4 end in
  `std::abort()`, and 1 is misreported by llvm-cov. CI fails on a missed or
  partial line that is not listed, and on a listed line that a test now
  reaches. The coverage floors rose to 92.1% lines and 86.0% branches, from
  89.4% and 83.0%. MC/DC stays reported and is not gated.

### Changed

- **A release is verified on the tagged commit itself.** A pull request's CI
  run is no longer repeated when it merges: `main.yml` checks that the run
  passed on the exact tree the merge put on `main` and measures the commit,
  and runs the full CI when it cannot show that. A `v*` tag publishes only a
  commit whose `main-gate` and CodeQL analysis passed, and only after the full
  CI has run again on the tagged commit (`tools/release_gate.py`, #431). The
  full CI also runs nightly on `main`.

## [1.4.0] - 2026-10-19

**Highlights.** This release is about measurement. Each release now carries
what CI measured on every Cortex-M target: code, constant and RAM sizes
section by section, the static and runtime stack, and instruction counts under
QEMU. It also carries a comparison with the previous release, so a change too
small for a size budget still shows. Experimental types get their own tier,
`metl/exp/`, starting with a packed bitset. Ten containers get a `swap` that
moves each element once. `expected`, `variant` and the hash tables can be
`constinit`.

### Upgrading from 1.3.0

No code change is needed. Three things differ:

- `using std::swap; swap(a, b)` on one of the ten containers listed under Added
  now calls its own `swap`. If an element's move or swap throws, a sorted, heap
  or hash container is left empty; the others keep valid elements.
- A namespace-scope `expected` or `variant` is constant-initialized, in C++17 as
  well as C++20; so are `static_unordered_map` and `static_unordered_set` built
  as C++20. Each is ready before any dynamic initializer runs, and in C++20
  `constinit` accepts it.
- Headers under `metl/exp/` are not in `<metl/metl.hpp>` or the single header.
  Include them by name; they may change or go in a minor release.

### Added

- **Tier 2 opens (#335).** `include/metl/exp/` holds experimental types in
  `metl::exp`. They are not in `<metl/metl.hpp>` or the single header, may
  change or be removed in a minor release, and each header names the issue
  that says when it is promoted or removed.
- **`metl::exp::bitset<N>` (#336).** In `<metl/exp/bitset.hpp>`: N bits packed
  into 32-bit words, with `test`/`set`/`reset`, `count`, `any`/`none`/`all`,
  `find_first_set`/`find_first_clear`, shifts and equality. Everything is
  `constexpr`, and an index past the end stops the program at every hardening
  level.
- **Member and ADL `swap` for ten containers (#348).** `fixed_string`,
  `fixed_deque`, `fixed_queue`, `fixed_stack`, `fixed_priority_queue`,
  `ring_buffer`, `flat_map`, `flat_set`, `static_unordered_map` and
  `static_unordered_set` swap element by element. Swapping containers of n and
  m elements moves at most the larger of n and m elements (`n + m` for the hash
  containers), where `std::swap` moved every element three times. Each is
  `noexcept` when the element's move and swap are. If one throws, a sorted,
  heap or hash container is left empty, and the others keep valid elements.
  The free `swap` is declared only for swappable elements, so
  `using std::swap; swap(a, b)` still compiles for the rest.
- **A measurement record per release (#405, #404, #338).** Each release
  attaches `metl-X.Y.Z-measurements.json`: what main's CI measured for the
  tagged commit on each Cortex-M target. That is the code, constant, RAM and
  thread-local storage sizes section by section, the deepest static stack
  frame, the runtime stack high-water mark with and without LTO, and the
  instruction count of each benchmark region under QEMU. A value that was not
  measured is `null`. The size gate now classifies sections by ELF type and
  flags, so RAM under a name other than `.bss` or `.data` (thread-local
  storage, `.noinit`) is counted.
- **A comparison with the previous release (#409).** Each release also
  attaches `metl-X.Y.Z-measurements.md`, comparing those figures with the
  previous release's and naming the sections behind each change; the release
  notes include it. 1.3.0 has no record, so 1.4.0's says so; the first
  comparison comes with the next release.

### Changed

- **`static_unordered_map` and `static_unordered_set` are constant-initialized
  at namespace scope since C++20 (#408),** like the other containers.
  `constinit` on one now compiles, and a global one is no longer constructed at
  startup in link order. Their size and the code of a local one are unchanged.

### Fixed

- **`expected` and `variant` are constant-initialized at namespace scope, in
  C++17 as well as C++20 (#395).** Their default, value, error and in-place
  constructors were labelled `constexpr` but built the member with placement
  new, which no constant expression allows. So a global was constructed at run
  time in link order, and `constinit` on one failed to compile. They now build
  it in a union member initializer. `sizeof` and alignment are unchanged.

## [1.3.0] - 2026-10-15

**Highlights.** This release is about tests. A conformance suite now checks
each property, such as failure atomicity, invalidation rules, copying a type's
own element, constant initialization and agreement with the std counterpart,
across every type it applies to, so a bug class fixed in one type cannot stay
in another. Mutants check that each test fails when the code it guards breaks,
now also under QEMU for the Cortex-M-only paths. The new tests found the four
bugs fixed below. Every container now documents what invalidates its iterators
and references.

### Upgrading from 1.2.3

No code change is needed. Two things differ:

- A change, copy or move made to an `expected` from the destructor of its own
  member now fails `METL_HARDEN`. It used to destroy the old member twice; see
  Fixed.
- A namespace-scope `object_pool` built as C++20 is constant-initialized, so it
  is ready before any dynamic initializer runs, and `constinit` accepts it; see
  Fixed.

### Added

- **Every container states its iterator and reference invalidation rules
  (#340).** Each type checked by the conformance suite has an "Iterator
  invalidation" or "Reference invalidation" paragraph in its class
  documentation, saying which operations move or end the elements already
  held. The conformance suite checks that adding and removing behave as each
  paragraph says.

### Fixed

- **`expected` no longer destroys a member twice when the member's destructor
  changes it (#374).** Switching between a value and an error destroyed the old
  member while `has_value()` still named it, so a destructor that reached back
  into the same `expected` and changed it destroyed the old member again. The
  state now reads "switching" while a member is being destroyed, by any path,
  and a change, copy or move made from that destructor fails `METL_HARDEN`.
  This precondition is stated on both templates. `sizeof` is unchanged.
- **Allocating from `arena_allocator<0>` builds under GCC `-Wall -Werror`
  (#379).** GCC at `-O1` and above reported the record store into the
  zero-byte arena's placeholder as out of bounds. A zero-byte arena now returns
  null before touching that storage.
- **Emplacing an object larger than a static `arena_allocator` builds under GCC
  `-O2 -Wall -Werror` (#380).** GCC reported three `-Warray-bounds` errors for
  an arena in static storage, the usual embedded placement. `try_emplace` now
  returns null at compile time for an object that can never fit.
- **A namespace-scope `object_pool` is constant-initialized since C++20
  (#394).** Its default constructor was declared `constexpr` but left the slot
  storage uninitialized, so no pool could be constant-initialized: a global one
  was built at startup, in link order, and `constinit` on one failed to
  compile. It now zeroes the storage during constant evaluation only, as the
  containers do, so a local pool still stores nothing to it.

## [1.2.3] - 2026-10-13

**Highlights.** METL now builds with the minimum compilers the README states,
and CI checks each of them. Until now none had been built, and none built:
GCC 9 and 10, Clang 11, arm-none-eabi-gcc 10 and CMake 3.16 each rejected
some part of the library. The MSVC floor moves to 19.29, since 19.20 cannot
keep the constant-initialization guarantee the SPSC queues rely on.

### Upgrading from 1.2.2

No code change is needed. Two things differ:

- The MSVC floor is 19.29 (VS 2019 16.11). MSVC 19.20 to 19.28 are no longer
  supported; see Changed.
- `atomic_ref` over a `T` with padding, or aligned below its size, now accesses
  it as an unsigned integer of the same size; see Fixed. Its results are
  unchanged.

### Added

- **CI builds with the stated compiler floors.** The `compiler-floors` job
  builds and tests with GCC 9 and Clang 11, and builds for Cortex-M0 and
  Cortex-M4 with arm-none-eabi-gcc 10. None had been built since 1.0.0, and
  none built; the fixes below make them. MSVC is built with 19.29, the new
  floor (below).

### Changed

- **The MSVC floor is 19.29 (VS 2019 16.11), up from 19.20.** 19.20 was never
  built, and building it shows it cannot hold: in a Debug build, MSVC 19.20 to
  19.24 run a global `std::atomic`'s constructor again at startup, so a global
  `spsc_queue` or `spsc_byte_ring` is not constant-initialized and loses what an
  interrupt pushed before `main`. VS 2019 16.11 is the one VS 2019 release
  Microsoft still services, and the `compiler-floors` job builds and tests it.
- **`docs/SCOPE.md` corrects the reasons it gave for two types it turned down.**
  - Intrusive lists were rejected because their misuse was "not checkable".
    Destroying a linked node and linking a hook twice are both checkable, by a
    hook that records whether it is linked, as Boost.Intrusive's safe mode
    does. The rejection now rests on an unchecked list and on the lack of a case
    that handles cannot serve, and #337 tries a checked one in Tier 2.
  - `fixed_bitset` was deferred for lack of an in-library caller, but
    `handle_pool` keeps a `bool` per slot and is one. #336 measures whether one
    bit per slot pays there.
- **`docs/SCOPE.md` adds two rules.**
  - An experimental type's tracking issue states its promotion and removal
    criteria before the type lands. Removing one needs no deprecation cycle,
    only a CHANGELOG entry with the reason.
  - A type turned down or deferred records how that was checked, so the
    premise can be checked again. The two corrections above are why.

### Fixed

- **CMake 3.16 to 3.18 configure METL**, as `cmake_minimum_required(3.16)`
  says. The `metl` INTERFACE library carried a custom property, which CMake
  rejects on an INTERFACE target before 3.19. Nothing read it; it is gone.
- **`atomic_ref` over a `T` with padding, or aligned below its size, links
  without libatomic on Clang 11.** `load`, `store` and `exchange` went through
  `std::atomic<T>`, whose generic path that Clang leaves to libatomic, which
  bare-metal toolchains do not ship. They now go through an unsigned integer
  of `T`'s size, as `compare_exchange_*` already did for a padded `T`; a `T`
  aligned below its size now takes that path for every operation.
- **On Clang 11, `function_ref`, `fixed_function` and `fixed_any_invocable`
  with a reference return type refuse a callable that returns the referenced
  class by value**, as they do elsewhere (#259). The returned reference would
  dangle. That Clang's `__reference_binds_to_temporary` reports no temporary
  for a class prvalue, so that case is now checked directly.
- **Storing one `fixed_function` or `fixed_any_invocable` in another of a
  different capacity compiles with GCC 9 and Clang 11.** The converting
  constructors' constraint asked whether the wrapper itself was storable while
  its own move constructor was being resolved, a cycle those compilers reject.
  The constraint now uses `std::conjunction`, which stops at the first false
  condition.
- **`#include <metl/metl.hpp>` compiles on Cortex-M0/M0+ with GCC 12 and older
  and Clang 16 and older.** `mpmc_queue`'s check for a lock-free
  compare-exchange did not depend on the template arguments, so those compilers
  evaluated it when the header was included, not when a queue was used. The
  check now depends on `T`; using an `mpmc_queue` there still fails with the same
  message.
- **`flat_map`, `flat_set`, `static_unordered_map`, `static_unordered_set`,
  `fixed_priority_queue` and `scope_exit` compile with GCC 9 and 10** (also
  arm-none-eabi-gcc 10), the floors the README states. Their noexcept-specifiers
  named a helper constant declared further down the class; the standard allows
  that, but GCC 10 and older reject it. The helpers are now declared first.
  Broken since 1.0.0; the coro scheduler, which uses `fixed_priority_queue`, was
  broken with them.

## [1.2.2] - 2026-10-13

**Highlights.** A correctness patch from a third review, each finding reproduced
by a failing test before it was fixed. A long-running `coro::scheduler` could
remove the wrong task once its attachment numbers wrapped. `arena_allocator`
could destroy an object twice when a destructor re-entered it. `fnv1a_hash`
could read past the end of a `const char[N]`. On Clang for Cortex-M0, the SPSC
rings called the atomic library from interrupt context. `variant` no longer
copies a whole alternative onto the stack on every switch. A new conformance
suite checks each container property against every type that holds objects, so
a bug class fixed in one type is checked in all of them.

### Upgrading from 1.2.1

Correct code keeps compiling, except in two narrow cases marked below. Check
these against your code, and rebuild everything that shares a
`coro::scheduler` across a library boundary, as its size changes:

- `coro::scheduler` is one pointer larger. `try_attach*` can also return
  `false` when rounds nested inside polls hold every attachment number.
- `fnv1a_hash` has no non-template `operator()(const char*)` any more, so code
  that takes its address no longer compiles (narrow case 1). A `const char*`
  still hashes as before. A `const char[N]` is now hashed up to its first NUL
  and never past N.
- `flat_set<bool>::erase(s.begin())` now erases the first element, where it
  erased the key `true`. A transparent comparator's `erase(const K&)` no longer
  accepts an iterator.
- Detection results change where they were wrong:
  - `std::hash<metl::optional<T>>` is enabled only when `T` is hashable;
  - `emplace` / `try_emplace` on `flat_map` and `static_unordered_map` are
    constrained.
- `spsc_queue` and `spsc_byte_ring` now `static_assert` that their indices'
  `std::atomic` is lock-free, on every target but ARMv6-M. A target whose
  word-sized atomic takes a lock no longer compiles them, where it used to
  deadlock against an interrupt instead (narrow case 2).

### Added

- **Conformance suite, `tests/conformance/` (#320).** Each property is written
  once and checked against every type that holds user objects: the containers,
  the pools and the arena, 14 types in all. The first properties are:
  - removal commits before the destructor runs;
  - a destructor that empties the container again destroys nothing twice;
  - a full `try_` changes nothing;
  - the full capacity is available again after `clear`;
  - a moved-from container is empty and usable.

  `tools/check_conformance.py` fails when a public header is neither registered
  nor listed with a reason. A type that misses a property names its issue as a
  known gap, and the suite fails once that gap starts passing. It found the
  arena re-entrancy bug below (#312).
- **`erase(iterator)` and a free `erase_if`** for `flat_map`, `flat_set`,
  `static_unordered_map` and `static_unordered_set` (#313).
  - `erase(iterator)` returns the next position, so a loop can erase as it
    iterates.
  - The unordered containers never move an element on erase, so every other
    iterator stays valid.
- **C++20 three-way comparison and borrowed `span` (#316).**
  - `fixed_vector`, `fixed_string` and `optional` gain `operator<=>` under
    C++20, so a struct that defaults its own `<=>` can hold one of them.
    - `fixed_vector` compares its elements with synth-three-way.
    - `fixed_string` compares in the unsigned-char order its `<` uses.
    - `optional` compares as `std::optional` does, including against
      `nullopt`.
  - `span` is a borrowed range and a view under C++20, and a `span<const T>`
    can view an rvalue container for the duration of the call it is passed to.

### Changed

- **The coverage gate reads the same number as the Codecov badge (#308).**
  `tools/coverage.py` now computes its gated line and branch figures from the
  include/metl lcov file that CI uploads to Codecov, with Codecov's formula: a
  line that ran but has a branch that never went one of its ways is partial,
  not covered. llvm-cov's own line figure counted those lines as covered, so
  the gate read 91.5% while the badge showed 87%. That figure is still
  printed, for reference. The line floor moves to match. A `--self-test`
  canary checks the arithmetic.
- **`variant`: removed three range assertions that could never fire (#309).**
  `emplace<I>` and both `get_if<I>` asserted `I < sizeof...(Ts)` in their
  bodies. Their return type, `variant_alternative_t<I, ...>`, rejects an
  out-of-range `I` first, so the body was never instantiated. The diagnostic a
  caller gets is unchanged, and two compile-fail cases now pin it. The
  compile-fail ratchet drops from 7 to 5.

### Fixed

- **`coro::scheduler` removed the wrong task once attachment numbers wrapped (#310).**
  Each attachment took the next value of a `std::size_t` counter, and on a
  32-bit target that counter wraps after 2^32 attaches: 49.7 days at one
  re-attach per millisecond. After the wrap a new attachment could share its
  number with a long-lived one. The first to complete then removed the other,
  and the completed task stayed attached and kept being polled.

  Numbers now cycle through `2 * Capacity + 1` values, skipping any that an
  attached task or a running round holds. The reuse that took 49 days now
  happens every few attaches, and the tests exercise it.

  `try_attach*` is now bounded by `Capacity` squared. It can also return false
  when rounds nested inside polls hold every number. `sizeof(scheduler)` grows
  by one pointer.
- **`fnv1a_hash` read past the end of a `const char[N]` (#311).** A const array,
  such as a fixed-size name field read through a const object, bound the
  non-template `const char*` overload instead of the bounded array branch, and
  an unterminated one was read until a NUL turned up. Every `char` array, const
  or not, is now hashed up to its first NUL and never past N. The `const char*`
  overload is gone. A `const char*` argument takes the template, which hashes it
  as before; the address of `fnv1a_hash::operator()(const char*)` can no longer
  be taken.
- **`arena_allocator::rewind` destroyed an object again when its destructor
  re-entered the arena (#312).** `rewind` ran `~T()` while the object's record
  was still armed. A destructor that rewound the arena, such as an RAII scope
  guard allocated in it, destroyed the same object again; the review saw four
  destructor calls on one address. An object that a destructor allocated was
  released without its destructor running. The record is now disarmed before
  the destructor runs, and the walk looks again afterwards, so it destroys
  whatever the destructor allocated. The storage is released only once the
  destructor returns.
- **`flat_set<bool>::erase(s.begin())` erased the wrong element (#313).** Only
  `erase(key)` existed, and a flat container's iterator is a pointer, which
  converts to `bool`. So `erase(s.begin())` erased the key `true`, not the
  first element. The new `erase(iterator)` overload takes precedence for an
  iterator argument. A transparent comparator's `erase(const K&)` template no
  longer accepts iterators either.
- **`spsc_queue` and `spsc_byte_ring` called the atomic library on Clang ARMv6-M
  (#314).** ARMv6-M (Cortex-M0, M0+, M1) has no exclusive loads or stores, so
  Clang lowers every `std::atomic` access there to `__atomic_load_4` /
  `__atomic_store_4` calls, even a relaxed word load. Depending on the runtime,
  those are a missing symbol or compiler-rt's lock-based fallback, which an
  interrupt can deadlock against; GCC inlines them, so only Clang builds were
  affected. On ARMv6-M the indices are now volatile words with DMB barriers,
  on every compiler. Everywhere else they stay `std::atomic` and must be
  lock-free, checked by a `static_assert`. A CI row builds the index
  operations with Clang for a Cortex-M0 and fails on any `__atomic_` reference.
- **`variant` no longer copies a whole alternative onto the stack on every switch
  (#315).** Changing the alternative built the new value in a local first, in
  case an argument lived inside the alternative about to be destroyed:
  - `emplace` built a temporary;
  - assignment from another variant built a backup variant.

  With a 1 KiB alternative every switch used more than 1 KiB of stack (1072 to
  1104 bytes with GCC 16 and Clang), against 32 for `std::variant`, even under
  `-fno-exceptions`, where the copy buys nothing.

  The value is now constructed in place, the way `std::variant` does it,
  under three conditions:
  - nothing can alias: `emplace` has no arguments, or a single argument of the
    target type, or an assignment copies or moves from another variant that
    lies outside this one;
  - the argument's address is outside the storage;
  - the construction cannot throw, or exceptions are off.

  Any other case keeps the temporary, in an out-of-line function so that it
  costs stack only when it runs. `metl_variant_stack_frame` gates the frames.
  `cmake/CheckStackFrames.cmake` now reads GCC's `.su` names correctly: they
  contain semicolons, which CMake split into list elements.
- **Three vocabulary types now accept what their std counterparts accept (#316).**
  - `std::hash<metl::optional<T>>` was enabled for every `T` and always
    `noexcept`. Detection such as `is_invocable` picked it for an unhashable
    `T` and then failed inside it. It is now enabled exactly when
    `std::hash<std::remove_const_t<T>>` is, and `noexcept` exactly when that
    hash is.
  - `scope_exit` rejected a `const` callable whose `operator()` is not `const`.
    Its constructor's exception handler called the argument even when storing
    it could not throw. The handler now calls it only where it can run.
  - `function_ref` rejected a function pointer whose signature only converts,
    such as `int (*)(long)` for `function_ref<int(int)>`, although a lambda
    with that signature binds. It now binds.
- **The containers now work with C++20 iterators and range adaptors (#316).**
  - `fixed_vector::try_assign` and `try_insert` from an iterator pair rejected
    C++20 forward iterators, such as `views::iota` and `views::transform`,
    whose legacy iterator category is only input. From C++20 they check
    `std::forward_iterator` and measure with `std::ranges::distance`.
  - `emplace` / `try_emplace` on `flat_map` and `static_unordered_map` were
    unconstrained. Detection, such as `ranges::to` probing
    `emplace(end(), x)`, saw them as usable and then failed inside them. They
    are now constrained on constructing the key and the value.
  - `fixed_string`, `flat_map` and `flat_set` gain `difference_type`.
- **Portability gaps (#316).**
  - `wait.hpp` did not assemble on an ARMv6K core in Thumb-1 mode, such as an
    ARM1176 built with `-mthumb`. That configuration now uses the
    compiler-barrier fallback, and the `arm-hints` CI job covers it.
  - The bit operations on `mmio_register` / `mmio_ptr` did not compile for an
    `enum class` register type. They now work through its underlying integer.
    `set_bits` gains the `bool` static_assert its siblings have.
  - `handle_pool` now documents that a handle from one pool also resolves in
    another pool of the same type. Nothing checks which pool issued it.
- **`fixed_vector` under AddressSanitizer reported a false use-after-poison when
  an element's destructor re-entered the vector (#321).** Removal shrinks before
  it destroys, so a destructor may call `clear()` on its own vector. That nested
  call poisoned the tail, including the slot whose destructor was still
  running, and the destructor's next write to its own members was reported. The
  tail is now poisoned only once the outermost element destructor has returned.
  Builds without ASan are unchanged.

## [1.2.1] - 2026-10-11

**Highlights.** A correctness patch from a second review of 1.2.0, each finding
reproduced by a failing test before it was fixed. A scheduler task could be
polled through a stale function after its address was reused, and
`run_until_idle` could return with work attached. A `fixed_function` returning
a reference could dangle, and an empty one converted to another capacity
claimed a target. A namespace-scope queue or container could lose what an
interrupt pushed before `main()`. Since C++20 the zero-empty containers are
constant-initialized, and CI now builds and tests C++23 and C++26 too.

### Upgrading from 1.2.0

Correct code keeps compiling. Each change below was silently wrong before;
check these against your code, and rebuild everything that shares a
`coro::scheduler` across a library boundary, as its size changes:

- `coro::scheduler`: attaching a task that is already attached is a
  `METL_HARDEN` precondition violation, at every level. Each slot is one
  `std::size_t` larger, and `run_until_idle` now also runs tasks attached
  during a round.
- `fixed_function` and `fixed_any_invocable`: a reference-returning signature
  rejects a callable whose result would bind it to a temporary; an over-aligned
  callable, or one whose move may throw, is no longer a viable conversion, so
  `std::is_constructible` says no and overload resolution can pick another
  candidate.
- Constructors that run user code are `noexcept` only when that code is:
  `static_unordered_map`/`_set` (default and move), `lookup_table`,
  `scoped_lock` and `scope_exit`.
- `ring_buffer<T, 0>::push_overwrite` is a compile error; it always aborted.
- The `crc8`/`crc16`/`crc32` overloads over `const void*`, and `fnv1a` over
  `const T*`, are no longer `constexpr`: they could never be constant-evaluated.
- `parse_*` and `format_*` are `METL_NODISCARD`; `fsm::dispatch` no longer is.

### Fixed

- `versioned_handle{index, 0}` was not valid, yet compared unequal to the null
  handle `versioned_handle{}`, so `h == handle{}` and `!h.valid()` disagreed.
  The header already said a zero generation makes the null handle. Construction
  and `from_packed` now give every zero-generation handle the single null
  representation, so `==` and an `atomic_handle` compare-exchange agree.
- Since C++20, `fixed_vector`, `fixed_stack`, `fixed_priority_queue`,
  `flat_map`, `flat_set`, `ring_buffer`, `fixed_queue`, `fixed_deque`,
  `static_message_queue`, `fixed_function` and `fixed_any_invocable`, and
  `guarded` over them, are constant-initialized at namespace scope, so an
  interrupt that fires during start-up can no longer have its pushes wiped
  by a constructor that runs later in link order. Their default
  constructors zero the element buffer only during constant evaluation:
  a local one stores nothing, as before. In C++17 they stay dynamically
  initialized, as `std::vector` does; `lock.hpp` states the rule and which
  types it does not cover.
- `coro::scheduler` accepted the same task twice. Each `run_once` then polled
  it twice, and because `detach` and completion each remove one entry, the
  scheduler went on polling a task the caller had detached or destroyed.
  Attaching a task that is already attached is now a precondition violation
  checked by `METL_HARDEN`, at every hardening level. `try_attach*` still
  returns `false` only when the scheduler is full.
- `event_dispatcher::dispatch` called a listener subscribed from inside
  another listener for the current event when it landed in a later slot, and
  not when it reused an earlier free one. `dispatch` now calls the listeners
  subscribed when the event began and still subscribed at their turn, so a
  listener subscribed mid-dispatch hears the next event wherever it lands. The
  header states the rule, including that a `dispatch` raised from a listener
  is a new event.
- `parse_uint`, `parse_int`, `parse_hex`, `format_uint`, `format_int` and
  `format_hex` are now `METL_NODISCARD`, as their `try_` forms already were.
  Each one's return value is its only output: the parsed value, or the span
  written, which is the only record of the text's length. A call that drops
  it now warns. SCOPE.md R3 and `tools/check_api_contract.py` cover them.
- Five constructors were `noexcept` while running code the user supplies, so an
  exception from that code called `std::terminate` instead of reaching the
  caller. Each is now `noexcept` exactly when what it constructs is:
  `static_unordered_map` and `static_unordered_set` (default-constructing
  `Hash` and `KeyEqual`), `lookup_table` (value-initialising its entries),
  `scoped_lock` (`Lock::lock()`), and `scope_exit` with `make_scope_exit` and
  `METL_SCOPE_EXIT` (storing the callable). `scope_exit` now also follows
  P0052: when storing the callable throws, it calls the callable before the
  exception propagates, so the cleanup still happens.
- `fsm::dispatch` was `METL_NODISCARD`, so `machine.dispatch(event);` warned.
  Its bool answers whether a transition fired; it does not report a failure,
  and SCOPE.md R4 keeps such answers discardable, as `erase`'s is.
  `tools/check_api_contract.py` now enforces R4 for these names.
- `arena_allocator::allocate(0, alignment)` returned `nullptr` for a
  non-power-of-two alignment instead of stopping at the `METL_HARDEN` check,
  because the empty request returned first. `monotonic_buffer` already checked
  the alignment whatever the size; both now do.
- Object-lifetime rules no tool reports and no compiler is known to exploit:
  `object_pool::index_of`, reached from every `destroy` and `contains`,
  laundered a pointer to slot 0 whether or not a `T` lived there and
  stepped it past that one object; it now computes its bounds as integers
  from the slots' addresses. `fixed_function`, `fixed_any_invocable` and
  `arena_allocator` reached the stored object from a pointer to its first
  byte without `std::launder`; they now launder it. `expected<T, E>` kept
  its value in a union whose members were never made active; it now uses
  one aligned byte buffer, as `variant` does, with the same size and
  alignment. `optional` documents the C++17-only rule it keeps for
  constexpr.
- `function_ref`, `fixed_function` and `fixed_any_invocable` with a
  signature that returns a reference accepted a callable that returns by
  value (with libc++; libstdc++ already refused it). The call then returned a
  reference to a temporary that died inside it. Such a callable is now refused
  at compile time, as is one whose result would only convert to the reference
  through a temporary (`int&` for `const long&`). A result that converts to
  the reference without one -- `std::reference_wrapper<T>` for `T&`, or a
  class whose conversion function returns `T&` -- stays accepted. C++23 makes
  the same rule part of `std::function`; where the compiler provides it
  (GCC 13+, Clang), its own answer is used.
- The converting constructors and assignments of `fixed_function` and
  `fixed_any_invocable` accepted, in their signature, a callable that is
  over-aligned or whose move may throw, then rejected it with a
  `static_assert` in the body. `std::is_constructible` and
  `std::is_convertible` said yes, and overload resolution chose the wrapper
  over a caller's fallback overload, so the build failed inside METL. Both
  conditions are now part of the constraints; `try_assign` keeps the
  `static_assert`s that name the failing condition.
- `spsc_queue`, `spsc_byte_ring` and `atomic_handle` can now be
  constant-initialized, and `METL_CONST_INIT` accepts them. Their constructors
  were not `constexpr`, so a namespace-scope instance was initialized at run
  time, in link order. An interrupt that fired during start-up -- enabled by
  another file's global constructor -- could push into the queue before that
  constructor ran, and the constructor then wiped what was pushed. An empty
  queue is all zero bytes, so a global one still lands in .bss; a
  stack-allocated `spsc_queue` zero-fills its slot storage on construction.
  `mpmc_queue` stays run-time initialized: its slots start at different
  sequence numbers, and doing that at compile time cost either flash or an
  extra operation on every push and pop. Its constructor documents this.
- `atomic_ref<T>::compare_exchange_strong` on a `T` with padding bits
  compared the padding too, through `std::atomic<T>`, so on an object whose
  padding held stale bytes it failed although every member was equal
  (libc++ at any level; libstdc++ at -O0). Where the compiler provides
  `__builtin_clear_padding`, it now compares value bits only, as
  `std::atomic_ref` does, and `store`, `exchange` and both compare-exchanges
  store values with their padding cleared. Without the builtin (Apple clang
  21, MSVC) the header documents the old behaviour.
- `flat_map` and `flat_set` with an element that cannot be move-assigned: if
  the last move of an insert -- the new element into the gap -- threw, the
  container kept a dead slot inside its size. Its destructor then destroyed
  that slot again and never destroyed the last element. The container is now
  emptied on that throw, as it already was when the shift itself threw.
- `flat_map::clear()` and `flat_set::clear()` -- and so their destructors and
  copy assignment -- moved every element into a temporary before destroying
  it. With an element whose move can throw, that called `std::terminate`
  inside the `noexcept` `clear()`, and in every case it cost one move per
  element. They now destroy from the back in place, moving nothing.
- Documentation: `atomic_handle` claimed a compare-exchange "cannot be
  fooled" by a recycled slot; with the default 16-bit generation it can,
  after 65535 recycles of that slot, and the header now says so.
  `deadline_scheduler`'s default `Tick` of `std::uint32_t` wraps after
  2^32 ticks, which its own header forbids; the template parameter now
  states the limit and points to `tick_extender`. `flat_map::clear()` and
  `flat_set::clear()` now state that an element's destructor may erase
  from the container but not insert into it.
- `coro::scheduler::run_once` re-checked each task of its snapshot by address
  only. A task detached and re-attached under another poll function during the
  round -- or a different object attached in its storage -- was then polled
  through the snapshot's old poll function, a call through the wrong type in
  the second case. Completion likewise removed whatever was attached at that
  address, so a task that re-attached itself from the poll in which it
  completed -- even with the same poll function -- was dropped. Each
  attachment now carries its own number, and `run_once` polls and removes
  exactly the attachments it snapshotted; anything attached mid-round, at
  whatever address and with whatever poll function, waits for the next round.
  Each slot grows by one `std::size_t`.
- `coro::scheduler::run_until_idle` stopped after a round in which no task
  yielded, even when a task attached during that round was still waiting:
  a task that hands off to its next step and completes left the step
  attached and unpolled, with `max_rounds` far from reached. It now runs
  until no task is attached or `max_rounds` rounds have run.
- `static_unordered_map` and `static_unordered_set` move constructors were
  `noexcept` whenever moving the elements and looking up keys could not throw,
  but they also move the `Hash` and `KeyEqual`. With one whose move can throw,
  moving the container called `std::terminate`. Those moves are now part of
  the condition, as they already were for the move assignment.
- The iterator of `fixed_deque`, `ring_buffer` and `fixed_queue` took the
  element's address for `->` with a raw `&`. For an element type that
  overloads unary `operator&`, `it->member` went through whatever that
  returned; with a deleted `operator&` it did not compile. It now uses
  `addressof`, as every other container does.
- Zero-capacity `ring_buffer`, `fixed_deque` and `fixed_queue`: emplacing
  into one, which is always full, returned `back()` or `front()` at
  `METL_HARDENING_NONE`, a reference to no object. That fallback is now
  guarded by `METL_HARDEN`, as `fixed_vector`'s already was.
  `ring_buffer::push_overwrite`, documented never to assert, aborted on a
  zero-capacity buffer at every level; calling it there is now a compile
  error.
- `crc8`, `crc16` and `crc32` over a `const void*`, and `fnv1a` over a
  `const T*`, were `constexpr` but could never be constant-evaluated: they cast
  a `void*`, or `reinterpret_cast`, to reach the bytes. In C++17 that makes
  the program ill-formed, no diagnostic required. They are no longer
  `constexpr` (the CRC overloads are `inline`); the `span` and
  `const unsigned char*` overloads remain `constexpr` for compile-time use.
- `crc8`, `crc16` and `crc32` built with GCC at -O2 or -O3 copied their
  nibble table onto the stack for every byte: a 64-byte frame and four
  vector stores per byte for CRC-32, 32 bytes for CRC-16 and 16 for CRC-8.
  The tables now live at namespace scope, so GCC reads them from `.rodata`
  as Clang already did, and a test fails if a CRC frame at -O2 reaches the
  size of the CRC-16 table.
- Converting an empty `fixed_function` or `fixed_any_invocable` to one of
  another capacity, another noexcept-ness, or to `fixed_any_invocable` gave
  an engaged wrapper: `if (f)` and `f != nullptr` held, and the call
  asserted inside the empty source. The result is now empty, as
  `std::function`'s converting constructor gives.

## [1.2.0] - 2026-10-10

**Highlights.** A correctness release. An audit of every header against its
documented contract, each finding reproduced by a failing test before it was
fixed: removal and insertion that a callback into the same container could
corrupt, checks that `METL_HARDENING_NONE` stripped although misuse then
corrupted memory, an `mpmc_queue` that clang compiled into a hang after 2^31
operations on a 32-bit target, and an `intrusive_ptr` whose ABI differed
between GCC and Clang. The headers now build clean under MSVC `/W4 /WX` and
`-Wpedantic -Wdeprecated`.

### Upgrading from 1.1.0

Most of what changes below was silently wrong before and is now a compile
error or a different (correct) result. Check these against your code:

- `intrusive_ptr` is no longer `[[clang::trivial_abi]]` by default. Clang
  passed it in a register and GCC in memory, so a program mixing GCC- and
  Clang-built objects crashed where one passed an `intrusive_ptr` by value to
  the other. This changes Clang's ABI for the type: rebuild everything that
  passes it across a function boundary. `-DMETL_INTRUSIVE_PTR_TRIVIAL_ABI=1`
  restores the old layout, for programs built by Clang alone.
- **Using** `irq_lock` (including as the default lock of `guarded` and
  `tick_extender`) is now a compile error on any target that has interrupts
  but no masking sequence in METL: ESP32 (Xtensa or RISC-V), Cortex-A/R, AVR,
  bare-metal RISC-V. It used to compile there to a lock that masked nothing.
  Pass a lock policy for the target; on a multi-core part such as the ESP32,
  that is the RTOS critical section. Builds under a hosted OS (Linux, macOS,
  Windows) are unchanged.
- `optional<bool>` can no longer be constructed or assigned from another
  `optional`. It used to compile, and stored the source's `has_value()` as the
  value: an empty `optional<int>` gave an engaged `optional<bool>` holding
  `false`. Test `has_value()` explicitly.
- `delegate::bind` for a const member function no longer accepts a
  temporary: it compiled on GCC and called through a destroyed object. Bind a
  named object.
- `coro::deadline_scheduler` runs tasks with equal deadlines in the order they
  were scheduled, where it used to follow heap position. Each scheduled entry
  is 8 bytes larger.
- An unrecognised `METL_HARDENING` value (such as `DEBUG`) is an `#error`; it
  used to select NONE. Two `METL_SCOPE_EXIT`s on one source line no longer
  compile.

### Fixed

- Comparing two `variant`s whose active alternative is not the first warned
  under GCC's `-Wnull-dereference` at `-O2`, failing `-Werror` builds: the
  comparison dereferenced `get_if`. It uses `get` now.
- `optional<const T>` did not compile: placement new needed the `const T*` as
  a `void*`. It now stores the unqualified type, constructs, assigns (by
  replacing the object, as `variant` does for an alternative it cannot
  assign) and returns `value_or` as `std::remove_cv_t<T>`, like
  `std::optional`.
- Containers and vocabulary types given a reference, function, array or `void`
  failed with errors from inside the header. `fixed_vector`, `fixed_deque`,
  `ring_buffer`, `fixed_queue`, `object_pool`, `handle_pool`, `optional`,
  `expected`, `variant`, `flat_map`, `flat_set`, `static_unordered_map`,
  `static_unordered_set`, `lookup_table`, `guarded` and `span` now refuse it
  in a `static_assert` that is the first thing the compiler reports.
- `flat_map`, `flat_set`, `static_unordered_map`, `static_unordered_set`,
  `optional` and `variant` ran an element's destructor before committing its
  removal. A destructor that erased itself (a self-unregistering handle) or
  reset its holder found itself still present and was destroyed twice; ASan
  reported a buffer overflow in `flat_map`. Removal now commits first and
  destroys after. A destructor must still not insert into the container or
  emplace into the `optional`/`variant` being emptied.
- `mmio_register`, `mmio_ptr`, `read_once` and `write_once` documented any
  trivially copyable type, but a class type cannot be copied from a volatile
  lvalue, so a register-overlay struct failed deep inside `register_access.hpp`.
  They now require a scalar type (integer, enum or pointer) and say so in a
  `static_assert`.
- `bit_floor` on `unsigned char` or `unsigned short` returned an `int` shift
  unconverted, a `-Wconversion` error in consumer builds.
- `bitfield`'s range check was `Lsb + Width <= bits`, which wraps for a huge
  `Lsb` and then passed. It is written so it cannot wrap.
- `coro::deadline_scheduler` broke ties between equal deadlines by heap
  position, so a task re-arming at `now` could be polled again ahead of tasks
  already due and starve them (four tasks re-arming at 0 ran 50, 0, 0, 50
  times in 100 dispatches). Equal deadlines now run in scheduling order. Each
  entry carries a 64-bit sequence number for it: 8 bytes more per scheduled
  task.
- `-DMETL_HARDENING=DEBUG` (the level's name rather than `METL_HARDENING_DEBUG`
  or `2`) silently selected NONE: the range check read the unknown identifier
  as 0, and every precondition check was compiled out. Anything but 0, 1, 2 or
  a `METL_HARDENING_*` macro is now an `#error`.
- A stripped `METL_ASSERT` (at `METL_HARDENING=0`) or `METL_DASSERT` (at FAST,
  the `-DNDEBUG` default) put its expression in `sizeof`, an unevaluated
  operand where C++17 forbids a lambda. An assertion with a lambda in it
  compiled in the checked build and failed in the stripped one. The expression
  is still type-checked and still never run.
- Clean under `-Wpedantic -Wdeprecated` again, which newer compilers broke for
  `-Werror` consumers: `METL_SCOPE_EXIT` used `__COUNTER__` (a C2y extension
  to clang 22+; it now uses `__LINE__`, so two guards on one line no longer
  compile), `METL_LIKELY_ATTR` gave `[[likely]]` in C++17 (now C++20 only), and
  `fixed_function` kept out-of-line definitions of `constexpr` static members
  that C++17 deprecates.
- Comparing a `fixed_string` with a string literal longer than its capacity
  aborted: there was no `const char*` overload, so the literal went through the
  asserting converting constructor. `==`, `!=`, `<`, `>`, `<=` and `>=` now take
  a `const char*` on either side and compare in place.
- The headers now build warning-free under MSVC `/W4 /WX`. `mpmc_queue`,
  `spsc_queue` and `spsc_byte_ring` raised C4324 (padding from their
  cache-line alignment, which is the point of it); `try_format_int` and
  `byteswap` instantiated their other `if constexpr` path as unreachable code
  (C4702); `bitfield` and `versioned_handle` reported a shift by the full
  width (C4293) in the arm of a guard that is never taken.
- `flat_set`, `flat_map`, `static_unordered_set`, `static_unordered_map`:
  inserting a key of another type found the position (or bucket) with the
  argument and then stored the converted key, so a narrowing or converting
  key landed where it did not belong -- the same `uint32` stored twice, or a
  `flat_set` out of order. The key is converted first.
- The moves of those four containers re-inserted every element, running the
  hasher or comparator, while being `noexcept` whenever the elements' moves
  were; a throwing hasher ended in `std::terminate`. `flat_map` / `flat_set`
  now append the already-sorted source without comparing, and the unordered
  containers are `noexcept` only when the hasher and key comparison are.
- `fixed_vector`, `ring_buffer`, `fixed_queue`, `fixed_deque`,
  `static_message_queue`: when an element's constructor or destructor called
  back into the container that holds it. Removal ran `~T()` before shrinking,
  so a destructor that unregistered itself was destroyed twice, and one that
  cleared the container wrapped its size to `SIZE_MAX`. Insertion built the
  element before claiming its slot, so a constructor that pushed into the same
  container got the same slot, and `emplace_back` / `emplace_front` /
  `emplace` returned the inner element. Removal now shrinks first, insertion
  claims the slot first (undone if the constructor throws), and the emplace
  forms return the element they built.
- `fixed_function` / `fixed_any_invocable` assignment released the old
  target before copying the new one, so a target replacing itself with a member
  it carried (`slot = next_;`) was copied from a destroyed object. The new
  target is built first. `reset()` now empties the wrapper before destroying the
  target, so a target whose destructor resets the wrapper is destroyed once.
- `fixed_function`, `fixed_any_invocable` and `function_ref` claimed (through
  their constructors' constraints) to accept member pointers, then failed to
  compile deep inside the header when given one. They refuse them up front.
  `event_dispatcher` with an rvalue-reference parameter is a `static_assert`
  instead of an error inside `dispatch`.
- `coro::protothread`: a yield inside a `switch` of the caller's own put its
  `case` label in that inner switch, so the next `run()` skipped the rest of
  the body and reported the task done. Resuming there now aborts through
  `METL_HARDEN`; the limitation is documented with the others.
- `variant` assigned the alternative it already holds by destroying and
  reconstructing it instead of calling `T::operator=`, which lost state a type
  keeps across assignment (`intrusive_ref_counter`'s count). It now assigns in
  place, and falls back to reconstruction only for an alternative with no
  assignment operator.
- `variant::emplace` of an alternative that cannot be moved, from an argument
  inside the variant, constructed from the object `reset()` had just destroyed.
  That case now aborts (`METL_HARDEN`); the documented aliasing guarantee was
  corrected to say it holds when the target is movable.
- `mpmc_queue` compared its free-running tickets by converting each to
  `ptrdiff_t` and subtracting, which overflows once the counters straddle
  half the range -- after 2^31 operations on a 32-bit target. That is
  undefined behaviour, and clang at `-O1` and above compiled it into a
  `try_push` that never returned. The distance is now taken in unsigned
  arithmetic.
- `try_format_uint` / `try_format_int` / `try_format_hex` (and the asserting
  forms) narrowed `__int128` to 64 bits silently -- 2^64 printed as `"0"`.
  A wider-than-64-bit integer is now a compile error there.
- Under libstdc++ (GCC, and clang on Linux) the C++20 constexpr path of
  `optional`, `expected` and `variant` was off unless `<memory>` had been
  included first: `detail/construct.hpp` tested the library's feature macro
  before including the header that defines it. Which declarations a TU saw
  therefore depended on include order.
- `wait.hpp` (`cpu_relax`, `send_event`, `wait_for_event`) emitted
  `YIELD`/`SEV`/`WFE` on every ARM core, so it did not assemble for ARM9 or a
  non-K ARM11. Those cores now get the compiler-barrier fallback; ARMv6K,
  ARMv6T2, ARMv6-M and later are unchanged.
- `irq_lock` no longer compiles to a no-op on targets with real interrupts
  (see Upgrading above). Cortex-M with GCC or Clang is unchanged.
- Containers, `optional`, `variant`, the pools, the allocators and
  `fixed_function` construct elements with `::new`. An element type that
  deletes its own `operator new` (the usual way to forbid heap allocation)
  did not compile in `object_pool`, `handle_pool`, `fixed_deque`,
  `ring_buffer`, `fixed_queue`, `static_message_queue`, `variant`,
  `flat_set`, `fixed_function` and the three allocators.
- `arena_allocator::try_emplace`: when `T`'s constructor allocated from the
  same arena, `~T()` was registered on the inner allocation's record, so
  `rewind`/`reset` ran it on the inner object and never ran the inner
  destructor. Destructors still run in reverse allocation order, so `T`'s
  destructor must not use what its constructor placed in the arena.
- `object_pool` / `handle_pool`: a constructor that emplaced into the same
  pool got the same slot; a destructor that called back into the pool
  (a self-unregistering handle) destroyed itself twice, and one that
  emplaced could be handed the slot still being destroyed. Slots are now
  claimed before construction and released after destruction.
- `object_pool::destroy` / `contains` rejected a pointer into the middle of
  a slot only by accident of layout; they now reject it.
- `handle_pool` / `versioned_handle` with a `bool` generation is a compile
  error: the generation never advanced, so stale handles stayed valid.
- Library code takes a user object's address with `addressof`, not `&`. A
  type with its own `operator&` got that operator's result: `optional::emplace`
  constructed at the address it returned, `flat_map`/`static_unordered_map`/
  `lookup_table::find` returned it, and `delegate::bind`,
  `scheduler::try_attach_protothread`, `atomic_ref` and `fnv1a_hash` used it.
  A type that deletes `operator&` did not compile in those.
- At `METL_HARDENING_NONE`, misuse no longer corrupts memory, hangs, or hands
  back a hazard: these checks are now `METL_HARDEN`, which no level strips.
  The rule for which checks are, and which stay `METL_ASSERT`, is in
  `config.hpp`.
  - `fixed_vector`: a position outside `[begin, end]` for insert/emplace,
    `erase` on an empty vector or a reversed range, `resize` past `Capacity`
    (looped forever), `assign` from its own range (read destroyed elements),
    and `emplace_back` on a `Capacity`-0 vector.
  - `flat_map` / `flat_set`: `emplace` of an existing key stored it twice.
  - `span`: a fixed extent built over the wrong count, and `first`, `last`,
    `subspan` past the end, produced a view larger than its storage.
  - `fixed_string::try_assign` / `try_append` with a null pointer.
  - `fixed_function`, `fixed_any_invocable`, `function_ref` built from a null
    function pointer stored it as engaged; calling an empty one, or an empty
    `delegate`, jumped to address 0 (the vector table on Cortex-M).
  - `intrusive_ptr` releasing a zero count wrapped it to `SIZE_MAX`.
  - `parse_int` / `parse_uint` / `parse_hex` returned a result built from the
    error.
  - `mmio_ptr` from a misaligned address, and a misaligned `atomic_ref`.

## [1.1.0] - 2026-10-09

**Highlights.** `tick_extender`, the non-wrapping tick that
`coro::deadline_scheduler` needs; two concurrency defects that a
documentation audit surfaced (a third thread's `size_approx()`, and an
`irq_lock` that could not mask on one class of compiler); and that audit's
result -- every comment and document checked against the code it describes.

### Upgrading from 1.0.0

Nothing that compiled and behaved correctly changes. Two things become
visible where they were silently wrong:

- On a Cortex-M target built by a compiler without GNU inline assembly (IAR,
  for example), **using** `irq_lock` is now a compile error instead of a lock
  that masked nothing, and `has_irq_masking` is false there. Supply a lock
  policy built on that compiler's intrinsics.
- `size_approx()` (and `empty()` / `full()` derived from it) on the SPSC
  queues, read from a thread that is neither producer nor consumer, now stays
  within `[0, Capacity]`; it could previously read nearly `SIZE_MAX`.

### Added

- **`tick_extender<Bits, Lock>`** (`<metl/tick_extender.hpp>`): widens a
  wrapping hardware counter (1 to 63 bits) into a monotonic 64-bit tick -- the
  tick `coro::deadline_scheduler` needs, which it used to leave the caller to
  build. `now(read)` takes the function that reads the counter and calls it
  inside the lock (`irq_lock` by default), so an ISR cannot update the clock
  between the read and the update; there is no overload taking a raw value.
  Calls must be less than one period apart. A `read()` that is signed or
  narrower than `Bits` is a compile error.

### Fixed

- **The Conan recipe declared the wrong license.** `conanfile.py` said
  `MIT`; METL is Apache-2.0 (`LICENSE`, and the ESP-IDF manifest already said
  so), and the Conan package metadata now matches.
- **`size_approx()` read by a third thread could report nearly `SIZE_MAX`.**
  `spsc_queue` and `spsc_byte_ring` subtracted two counters loaded while the
  producer and consumer were moving them; a pop between the two loads wrapped
  the result, so a queue of four "held" 1.8e19 elements and `empty()` /
  `full()` were both wrong. All three queues now share
  `detail::clamped_index_distance`, which keeps the hint in `[0, Capacity]`
  whatever order the loads land in. From the producer or the consumer the
  values were and are accurate.
- **`irq_lock` claimed to mask interrupts where it could not.** On a Cortex-M
  target built by a compiler without GNU inline assembly (IAR, for example),
  `METL_HAS_IRQ_MASKING` was 1 while `irq_lock` compiled to a compiler
  barrier -- a lock that masks nothing. There, `has_irq_masking` is now false
  and using `irq_lock` is a compile error naming the fix; including the header
  is unaffected.
- `event_dispatcher::unsubscribe` is no longer `[[nodiscard]]`: its boolean
  answers "was it registered", like `erase` and `cancel`, which is why the API
  contract already listed it as a question.
- `try_parse_int` computes its overflow bounds at compile time, as its comment
  said it did; two of the four were runtime divisions an unoptimised ARMv6-M
  build would have kept.
- **METL compiles with MSVC.** `compiler.hpp` -- included by every header --
  used `__has_cpp_attribute` in an ordinary expression, which only GCC and
  Clang accept (the standard allows it only in `#if`), so every header failed
  on MSVC. And `metl::cxx_standard` read `__cplusplus`, which MSVC leaves at
  `199711L` without `/Zc:__cplusplus`; it now uses `_MSVC_LANG` there. No
  Windows build had ever run in CI; a `windows-2025` / MSVC row now does.
- **`fixed_string` and `monotonic_buffer` build cleanly with GCC 15+ and
  `-Werror`.** GCC 15 analyses the refused path -- a literal longer than the
  capacity, a request larger than the buffer -- where the bounds check has
  already returned, and reported the dead subscript there as undefined
  behaviour (`-Waggressive-loop-optimizations`, `-Warray-bounds`). Both now
  write through a pointer. No behaviour change.

### Changed

- CI moved to Ubuntu 26.04 runners (GCC 15, clang-tidy 21), Zephyr 4.4.2 LTS
  and ESP-IDF 6.0.3. The instruction-count budgets and the
  clang-tidy ratchet were re-measured on the new toolchains;
  `portability-avoid-pragma-once` (new in clang-tidy 21) is disabled because
  `#pragma once` is a design decision here.
- **Releases are gated on main's CI.** A `v*` tag now publishes only a commit
  that is on `main` and whose full `ci-gate` and CodeQL analysis passed there
  (`tools/release_gate.py`); the release job
  waits for a CI run still in progress, and refuses a branch commit or a
  failed one instead of shipping it after a single host build.
- **Conventional Commits are checked.** `tools/check_commit_message.py`
  holds the type list (`build chore ci docs feat fix perf refactor revert
  style test`) and the 72-character subject rule; CI checks every
  pull-request title (`pr-title`, a required check) and `pre-commit install`
  adds a commit-msg hook.
- Documentation-only pull requests also skip the CodeQL analysis and PR
  fuzzing (both still report, as required checks must). The classification
  (`tools/classify_change.py`, with a self-test) diffs with `--no-renames`:
  renaming a header to `.md` used to read as documentation-only and skip every
  check.
- A push to `main` checks the commit subject that landed, since the
  squash-merge dialog can edit it after `pr-title` passed; a non-conforming
  subject turns `main` red, and the release gate will not tag it.
- **Faster CI on the same checks.** The compile-failure cases and the
  `fuzz-smoke` harnesses run in parallel (one per core) instead of one after
  another: `check_compile_fail.py` 11.8 s -> 1.8 s, `fuzz-smoke` 330 s ->
  106 s, with each harness's 25 s budget unchanged. `fuzz-smoke` was the
  longest job, so it set the length of every CI run.
- The Zephyr job no longer pulls the multi-gigabyte Zephyr CI container
  (235 s of its 4.5 min); `action-zephyr-setup` installs only the ARM
  toolchain and QEMU, with the same `west build` and twister-on-QEMU gates:
  4m26s -> about 2 min.
- Every push to `main` now gets its own CI run: a merge no longer cancels the
  still-queued run of the merge before it, so each commit on `main` has a full
  result.
- Issue forms (bug report, feature request) and a pull-request template; blank
  issues are off and security reports are routed to private advisories. The
  README has a logo header and links the API documentation.
- `pre-commit install` now also installs a pre-push hook, `tools/pre_push.py`,
  that runs every CI check a workstation can run (checker self-tests, source
  gates, Release `-Werror` builds with each compiler found, ASan+UBSan) before
  a push.

## [1.0.0] - 2026-10-05

The first stable release. From here on METL follows Semantic Versioning: the
public API -- every header under `include/metl/` except `detail/`, everything in
namespace `metl` except `metl::detail`, and the documented `METL_*`
configuration macros -- changes incompatibly only in a new major version.
Hash *values* are not part of that promise (see `fnv1a_hash` below).

**Highlights since 0.1.0-alpha2.** Three whole-tree reviews found and fixed
about sixty defects -- aliasing, exception safety, hashing, `noexcept` paths
that terminated the program, memory safety at `METL_HARDENING_NONE` -- each with
a regression test that failed first. The contiguous containers are now
well-defined C++17. Every container's iterator-invalidation rules are documented
in `docs/CHOOSING.md`.

### Upgrading from 0.1.0-alpha2

Changes that can break or alter existing code -- loud ones (compile errors,
asserts) first:

- **Compile errors:** copying or moving an `arena_allocator`;
  `expected::swap` when neither `T` nor `E` is nothrow-movable;
  `fixed_function` / `fixed_any_invocable` storing a callable whose move can
  throw; `bitfield<..., bool>` and the mmio bit helpers on `bool`;
  `static_message_queue<T, 0>`; `bit.hpp` functions on types wider than 64 bits.
- **New asserts:** `fixed_vector::insert(pos, first, last)` / `assign(first, last)`
  with the vector's own range; a null function pointer of a converting
  signature stored in `fixed_function`; empty pops and a full positional
  `emplace` now trip `METL_HARDEN` even at `METL_HARDENING_NONE`.
- **Silent changes:** `o = {}` on a scalar `optional` now resets it;
  `fnv1a_hash` values changed (recompute anything persisted); the unordered
  containers rebuild on inserting a new key instead of on erase, so a pointer
  from `find` held across such an insert can now dangle; `arena_allocator`
  destroys its remaining objects when it goes out of scope; a throwing
  constructor during `emplace` now leaves the old value in place.
- **`noexcept` answers changed:** lookups of the flat and unordered containers,
  `spsc_queue`/`mpmc_queue` pushes, `lookup_table` lookups and
  `fixed_priority_queue::pop` are `noexcept` only when the user code they call
  cannot throw; `fsm::dispatch` is no longer `noexcept`.

### Changed

- **User code that throws no longer terminates the program behind a `noexcept`**:
  `spsc_queue`/`mpmc_queue` `try_emplace`/`try_push(const T&)`
  and `lookup_table`'s lookups are `noexcept` only when the type's operations are
  (`mpmc_queue` now constructs a throwing element before claiming a slot, so a
  throw cannot stall consumers); `fsm::dispatch` is no longer `noexcept`; the
  unordered containers skip the tombstone rebuild for elements whose move can
  throw. **`fixed_function` / `fixed_any_invocable` reject a callable whose move
  can throw** (compile error) -- the wrapper's own moves are `noexcept`.
- **CI** (no library change): runners pinned to `ubuntu-24.04` (`zephyr` moved
  off `ubuntu-22.04` too; it runs inside the Zephyr CI container), `macos-26` (the
  `macos-14` image is deprecated, with brownouts from 2026-10-05) and
  `windows-2025`; Renovate replaces Dependabot; ccache on the CMake jobs;
  documentation-only pull requests skip the builds, with `ci-gate` accepting a
  skip only on that path; superseded ClusterFuzzLite PR runs are cancelled and
  the two corpus writers serialised.
- **`static_unordered_map` / `static_unordered_set`: the tombstone rebuild runs
  on inserting a new key, not on `erase`**. It used to run
  inside `erase` and moved live elements behind an iterator, so the
  erase-while-iterating loop that is safe on `std::unordered_map` skipped
  elements. `erase` now never moves another element; inserting a new key may
  invalidate all iterators, pointers and references -- the open-addressing rule
  (`absl::flat_hash_map`, `boost::unordered_flat_map`). **Silent change:** a
  pointer from `find` held across an insert of a new key could not dangle
  before and now can. The occasional rebuild latency moves from `erase` to
  insertion; the progress-guarantee tables say so.
- **Iterator-invalidation rules for every container** are documented in
  `docs/CHOOSING.md`.

### Changed (breaking: hash values)

- **`metl::fnv1a_hash` hashes by value**. It is transparent,
  so equal values must hash equally across types, and three cases did not:
  - `metl::fixed_string` was hashed by its object bytes, including stale bytes
    past the terminator: two equal strings could hash differently and
    `static_unordered_map::find` missed. Any character range (`data()` ->
    `const char*` plus `size()`) now hashes its characters, so `fixed_string`
    of any capacity, `span<const char>` and `const char*` interoperate.
  - Integers hashed `sizeof(T)` bytes, so `find(5)` missed a `long` key `5L`.
    Integrals and enums now hash their value widened to 64 bits.
  - `metl::fnv1a(const T*, len)` hashed `len` bytes; it is documented, and now
    behaves, as `len` elements.

  Hash values for those arguments change. In-memory tables are unaffected;
  anything that stored one of these values must recompute it.

### Added

- **`metl/parse.hpp` — bounded text-to-integer**, the mirror of `metl/format.hpp`.
  Six functions in `try_`/asserting pairs: `parse_uint`, `parse_int`, `parse_hex`
  and their `try_` forms. The input is a `metl::span<const char>` and never a
  `const char*`, because METL can bound a span and cannot bound a NUL scan — and
  wire data has no terminator. Overflow is reported (`parse_error::out_of_range`),
  never wrapped. No `<charconv>`, no `strtol`, no locale, no floating point.
  `examples/wire_values.cpp` parses a telemetry line and self-checks that `256`
  into a `std::uint8_t` and `-32769` into an `std::int16_t` are refused.
- **`tools/check_progress_guarantee.py`** — the I3 checklist item is now a gate.
  Every public header states a progress guarantee in `docs/SCOPE.md` §1's
  vocabulary; 43 headers gained one, having been measured at 10 of 51.
- **`tools/check_docs.py`** — checks the documentation claims a machine can
  settle: every `metl::` name resolves, every relative link exists, and every
  example the docs point at is registered in `examples/CMakeLists.txt`.

### Fixed

- **Re-examined trade-offs**:
  - `fixed_vector::insert(pos, first, last)` / `assign(first, last)` with the
    vector's own range now assert (it silently copied moved-from or destroyed
    elements; std makes it a precondition, METL checks it);
  - lookups and `erase` of `flat_map`, `flat_set`, `static_unordered_map` and
    `static_unordered_set` are `noexcept` only when the comparator / hasher /
    equality (and, for flat `erase`, the element move) cannot throw -- a throw
    used to terminate the program;
  - a hasher that throws during the unordered tombstone rebuild empties the table
    and propagates instead of terminating.
- **`emplace` from the object's own value**:
  `opt.emplace(*opt)`, `opt.emplace(opt->member)`, `v.emplace<0>(get<1>(v).x)`
  and same-state `e.emplace(e.value())` destroyed the current member before
  reading the argument (undefined behaviour in `std` too). The new value is now
  built first for movable types: one extra move on the engaged path, and
  `variant::emplace` is `noexcept` only if the target's move is too.
- **`fixed_vector`, `flat_map`, `flat_set`: `data() + i` is now well-defined C++17**.
  Elements lived in N separate byte buffers, so indexing
  across them was pointer arithmetic between unrelated objects; they now live in
  one buffer reached as a single implicitly created `T[N]`
  (`detail::array_storage`). No API, layout or `sizeof` change; generated code is
  identical at `-Os`.
- **Third review pass**:
  - empty `pop` on `ring_buffer`/`fixed_deque`/`fixed_queue`/`static_message_queue`
    at `METL_HARDENING_NONE` corrupted the container (now `METL_HARDEN`);
  - `fixed_vector::swap` leaked on a throwing move; `assign(n, v[0])` copied a
    destroyed element;
  - `expected` read a destroyed member when switching state from an argument
    that pointed into it;
  - the non-assignable `flat_map`/`flat_set` shift still double-destroyed on a
    throw; `fixed_priority_queue` lost its heap order on one (now cleared).
- **`arena_allocator` now destroys its remaining objects in its destructor, and
  is no longer copyable or movable** (a copy ran every destructor twice). Code
  that copied an arena stops compiling; code that relied on objects *not* being
  destroyed at end of scope changes behaviour.
- **`expected::swap` requires `T` or `E` to be nothrow move constructible**, as
  `std::expected::swap` does: with two throwing moves no rollback is possible.
- **Exception safety of the containers** (exceptions-enabled
  builds only). A copy or move constructor of `fixed_vector`, `ring_buffer`,
  `fixed_deque`, `flat_map`, `flat_set`, `static_unordered_map`,
  `static_unordered_set` or `static_message_queue` leaked the elements already
  copied when an element's copy threw; they now delegate to the empty
  constructor so the destructor cleans up. `flat_map`/`flat_set` insertion
  shifted with construct-then-destroy, so a throwing move left a destroyed slot
  to be destroyed again; it now move-assigns (as `std::vector::insert`) and, on a
  throw, clears the container to restore its sorted invariant (as
  `std::flat_map`).
- **Memory safety at `METL_HARDENING_NONE`**:
  `fixed_vector::emplace(pos, ...)` on a full vector and `pop_back()` on an empty
  one (also `fixed_stack::pop`) wrote out of bounds with asserts stripped; both
  are now `METL_HARDEN`. `monotonic_buffer::allocate` hardens its alignment like
  `arena_allocator`.
- **Low-severity fixes**: `mpmc_queue::size_approx` no longer wraps to
  ~`SIZE_MAX` under contention; `fixed_string` `<` compares as `unsigned char`;
  `span(ptr, 0)` is no longer ambiguous; a value-returning callable works in a
  `void` `fixed_function` / `function_ref`; `intrusive_ptr` `*`/`->` assert
  non-null; `deadline_scheduler` survives a nested `run_due`;
  `fixed_deque::emplace_front` is ordered for a throwing constructor;
  `event_dispatcher` never issues id 0.
- **Rejected at compile time now:** `bit.hpp` functions on a type wider than 64
  bits (they truncated `unsigned __int128`), `bitfield<..., bool>` and the mmio bit
  helpers on `bool` (could not clear a bit), `static_message_queue<T, 0>`.
- **Divergences from `std` and from METL's own documentation**:
  - `optional<scalar> o; o = {};` now **resets** `o`, as `std::optional` does; it
    used to engage it with `T{}`. Silent behaviour change for scalar `T` only.
  - `fixed_function` / `fixed_any_invocable` now assert on a null function
    pointer whose signature only converts to theirs; it used to be stored as an
    engaged target that jumped to address 0 when called.
  - `static_unordered_set::emplace` returns the existing element for a
    duplicate, as documented; it used to assert (or, with asserts stripped,
    construct over the live element).
  - `fsm::dispatch` called from a transition action now chains: the state passed
    through is neither entered nor exited. Hooks used to run `exit a, exit b,
    enter c, enter b`. Dispatching from an exit hook is a stated precondition.
  - `try_format_int` renders an unsigned value as itself; `UINT64_MAX` printed
    as `-1`.
  - `expected::emplace` / `emplace_error` no longer double-destroy when the new
    member's constructor throws (exceptions-enabled builds only).
- **Inserting or assigning a value that refers to an element of the same
  container read it after it was moved or destroyed**.
  Each case silently stored the wrong value:
  - `intrusive_ptr`: `p = p->next` destroyed the next node too and left `p` null.
  - `fixed_vector::insert`/`emplace`: `v.insert(v.begin(), v[0])`.
  - `flat_map::try_emplace`/`emplace`/`insert_or_assign`: a mapped value taken
    from the same map.
  - `ring_buffer::push_overwrite(rb.front())` on a full ring (use-after-free).
  - `variant`: switching alternatives from a subobject of the active one
    (use-after-free). The earlier fix had covered only the same-alternative case.
- **`metl::visit` silently truncated a visitor's result** when the visitor
  returned a different type per alternative. The result type was deduced from
  alternative **zero** and every other alternative was converted to it, so
  `metl::visit([](auto x) {
  return x; }, v)` on a
  `variant<std::int32_t, std::int64_t>` holding `5'000'000'000` returned
  `705032704` — no warning at default flags, no assert. `std::visit` rejects the
  same code at compile time (*"`std::visit` requires the visitor to have a
  single return type"*), and METL now does too, with a message naming the
  one-line fix. **Source-breaking** for callers who relied on the conversion:
  give the visitor an explicit return type.
- **`event_dispatcher` listener ids are 64-bit on every target**. They came
  from a `size_t` counter, which on a 32-bit target repeats after 2^32
  subscriptions, so a stale id could unsubscribe a newer listener.
  The per-slot `active` flag is gone (id 0, never issued, marks a free slot), so
  the cost on ARM32 is the counter only: `event_dispatcher<void(int), 4>` goes
  from 68 to 72 bytes. On a 64-bit host it shrinks from 136 to 104.

### Changed

- The code-size ratchet now **enforces** per-target `.text` budgets measured by
  CI, rather than printing them.
- `detail::is_plain_integer_v` moved from `metl/format.hpp` to
  `metl/detail/plain_integer.hpp`, shared with `metl/parse.hpp`. No public API
  change.
- The CRC headers' progress guarantees now state that their `const char*`
  overload is bounded by the caller's NUL, matching `hash` and `fixed_string`.
- **Repository tooling is Python only.** `tools/run_qemu_tests.sh`,
  `tools/coverage.sh` and `tools/clang_tidy_report.sh` are now `.py` scripts
  with the same options and output. The one shell script left is
  `.clusterfuzzlite/build.sh`, whose name and language the OSS-Fuzz build
  image requires.
- The internal working notes (`docs/AUDIT.md`, `docs/TODO.md`, `docs/RFP.md`)
  are no longer published. Code comments that cited them now carry their own
  reasoning; the design record is `docs/SCOPE.md`.
- Doc comments re-checked against the code: progress tables that named
  members which do not exist (`spsc_queue::clear`, `delegate::reset`,
  `fsm::state`, `coro::scheduler::attach`, ...), `atomic_handle`'s strong
  CAS and `exchange` (lock-free, not wait-free, on LL/SC targets), and
  `fsm::dispatch`'s throw behaviour (a throwing hook still terminates).

## [0.1.0-alpha2] - 2026-08-21

Second pre-alpha. The public API is still subject to change before 1.0 — and this
release contains a **breaking** change on purpose, because there was no tag yet to
be compatible with. See "Changed — BREAKING" below; migration is adding `try_` to
five names and checking results the compiler now points at.

### Changed — BREAKING

These land before the first tag on purpose. After v0.1.0 the same corrections
would cost a deprecation cycle; today they cost a recompile.

- **The recoverable-API contract is now uniform and machine-checked**
  (`docs/SCOPE.md` §9). METL has always offered two forms of every operation that
  can run out of capacity — `X(...)` asserts, `try_X(...)` reports — but the
  contract was applied unevenly, and the unevenness was invisible:

  - **`METL_NODISCARD` was missing from 22 of the 55 `try_*` entry points**, split
    by *when each header was written* rather than by any principle.
    `fixed_vector::try_push_back(x);` compiled silently while
    `fixed_queue::try_push(x);` warned — the same idiom with opposite safety in
    the same library, and the silent one was in the most-used container. Ignoring
    a `try_*` result is now a warning everywhere.

  - **`fixed_string::assign` / `append` → `try_assign` / `try_append`.** They
    returned `bool` for "did it fit" without the `try_` prefix, contradicting the
    rule the cookbook states. Their plain names now mean what they mean
    everywhere else in the library: assert on overflow.

  - **`flat_map` / `static_unordered_map`: `insert_or_assign` → `try_insert_or_assign`.**
    Sharper than a naming slip. `std::map::insert_or_assign`'s `bool` means *was
    it inserted rather than assigned*; this one meant *did it fit*. Borrowing a
    standard name and changing what its result means is the silent mislabelling
    the design principles forbid. `insert_or_assign` now exists as the asserting
    form and returns a reference, like `emplace`.

  Migration is mechanical: add `try_` to those five names, and check results you
  were ignoring (the compiler now points at every one).

### Added

- **`format.hpp` — bounded integer-to-text.** `fixed_string` could hold text but
  had no way to put a *number* into it, so the options were `snprintf` (pulls stdio
  into the image, allocates on some libcs, and reports what *would* have been
  written rather than what was) or a hand-rolled digit loop in every project.
  Six functions in `try_`/asserting pairs: `format_uint`, `format_int`,
  `format_hex`, each with a `try_` form that returns an **empty span** when the
  buffer is too small and leaves it untouched.

  Four decisions worth stating, because each could have gone the other way
  silently:

  - **No format string, and there will not be one.** A `{}`-parser is code and
    tables in the image of every target that links it, for an ergonomic gain a few
    explicit calls already deliver.
  - **The scratch buffer is the caller's.** A hidden one would have to be `static`
    — not reentrant, and this library is used from ISRs — or a stack temporary the
    caller cannot size.
  - **A too-narrow fixed hex width is refused, not truncated.**
    `format_hex(out, 0xabcd, 2)` returns empty rather than `"cd"`: a register dump
    missing its high nibbles is worse than no dump.
  - **Passing a signed value to `format_uint`/`format_hex` is a compile error**
    naming the reason, rather than a huge number at runtime.

  The signed path takes its magnitude in the unsigned domain, because `-value` on
  `LLONG_MIN` is undefined. Worth recording how that is actually guarded: on
  two's-complement hardware the naive negate produces the *right* number, so no
  assertion can see it — mutating the line back leaves every test green and makes
  **UBSan** report "negation of -9223372036854775808 cannot be represented". The
  test says so, so nobody later reads those assertions as covering it.

  Also mutation-tested: losing the zero case in the digit count, dropping the
  too-few-hex-digits refusal, and an off-by-one in the fit check are each caught
  (the first at compile time, by the test's `constexpr` check).

- **`docs/SCOPE.md` now distinguishes a leaf utility from a speculative type.**
  The "no in-library caller, so not yet" rule is about speculation, and two entries
  have now hit its seam — a driver's DMA region and a log line are called from
  outside METL by definition. Rather than granting a second ad-hoc exception, the
  rule is refined: for a leaf utility at the application boundary, the caller
  requirement is replaced by two harder questions the PR must answer — is the gap
  *structural* rather than "it would be nice", and is it exercised by a real,
  self-checking example that reaches the hard case. Everything that *can* have an
  in-library caller still must have one, so `fixed_bitset` and the compile-time
  string map stay deferred on exactly that basis.

- **`spsc_byte_ring` — a lock-free SPSC byte ring that hands out contiguous
  spans.** A driver does not want to push bytes one at a time; it wants an address
  and a length to hand the peripheral, then one "I moved n bytes" call.
  `ring_buffer` structurally cannot provide that — `detail/ring_core.hpp` states
  that a ring's elements are not contiguous — and `spsc_queue<std::byte, N>` turns
  a 256-byte frame into 256 push/pop pairs.

  **It makes no DMA-safety claim, deliberately.** METL has no portable
  cache-maintenance operation and `qemu-conformance` cannot model DMA coherency,
  so a "DMA-safe" label would be a claim the project cannot verify — which its own
  discipline forbids. The header says plainly that invalidating and cleaning is the
  driver's job, and the type is named for its concurrency contract rather than for
  DMA so the name cannot be read as a guarantee.

  The wrap is part of the API rather than hidden behind it: both spans stop at the
  physical end of the buffer, so `writable_span().size()` can be smaller than
  `writable_size()`. Returning two spans would push that two-step onto every caller
  including the ones that never wrap; mapping the pages twice needs an MMU and an
  OS. What *is* guaranteed and tested: an empty span means full (or empty) and
  nothing else.

  **A defect found while writing it up, worth recording because no positive test
  could see it:** the doc comment said `commit_write(n)` was bounded by the span
  you were handed, while the guard checked the total free space. Those differ
  exactly at the seam — eight bytes free of which two are contiguous — so
  `commit_write(8)` after a two-byte span was accepted and published six bytes that
  were never written and could not have been. `writable_span` and `commit_write`
  now share one helper so they cannot drift again, and
  `spsc_byte_ring_overcommit_test` is the negative control: it sets
  `METL_HARDENING 0` (so only a never-stripped `METL_HARDEN` can fire) and requires
  a forked child to die on the over-commit. Restoring the old guard makes that test
  fail, which is the only reason to trust it.

  `consume(n)` is deliberately *not* symmetric — it stays bounded by
  `readable_size()`, because consuming past the seam only discards bytes, so
  "drop everything queued" is a legitimate single call.

  Verified: mutation-tested (ignoring the wrap in either direction, and an
  off-by-one in `try_write`, are each caught; an equivalent `% Capacity` for
  `& mask` is correctly *not* caught), and a two-thread test under TSAN is clean
  while turning `commit_write`'s release store into a relaxed one produces a race
  and an abort.

- **`fixed_priority_queue` — a bounded binary heap — and `coro::deadline_scheduler`,
  its caller.** Admitted under the rule in `docs/SCOPE.md` that a public type needs
  a user inside the library, so the two ship together: `coro::scheduler` is
  round-robin, which means a task that only wants to run in 500 ms is still visited
  on every pass and has to check the clock itself. The deadline scheduler keeps
  tasks in the heap ordered by when they next want to run and polls only what is
  due, so an idle loop can sleep to `next_deadline()` instead of spinning. The
  worked example wakes 7 times where a 1 ms poll loop would have made 60 passes.

  Contract choices worth knowing, each of which could have been made silently and
  was not:

  - **`top()` is const-only.** A mutable reference would let a caller change the
    key the heap is ordered by, breaking the invariant for every later operation
    with no diagnostic. `push`/`emplace` return `void` for the same class of
    reason: the new element is sifted immediately, so its construction slot is not
    where it ends up and a returned reference would point at whatever moved there.
  - **The scheduler's `Tick` must not wrap.** It is compared with plain `<`. The
    usual fix for a rolling hardware counter — comparing signed differences — is
    not a strict weak ordering once the spread exceeds half a period, and a heap
    requires one, so the queue would misorder *silently* rather than fail. The
    header says to widen the counter where the overflow is observed instead of
    hiding the problem behind a comparator.
  - **`run_due` takes a `max_dispatches` bound.** A task may legitimately re-arm at
    a deadline that is already due (a catch-up timer); without the bound that is an
    unbounded loop, which I3 forbids.
  - **One slot is reserved for the running task's re-arm** while its poll is on the
    stack, so a poll that fills the scheduler cannot make the re-arm fail;
    `try_schedule` reports full one slot early instead.

  `erase_if` is the only way to remove something that is not on top, and is
  deliberately O(Capacity) with a Floyd re-heapify — a heap has no ordering to
  search by, so finding the victims is a full scan either way. It is what makes
  `deadline_scheduler::cancel` possible.

  Verified beyond "the tests pass": a new `fuzz_priority_queue` harness checks the
  heap property, the size bookkeeping and `top()`-dominates-the-array after *every*
  operation, and both it and the unit tests were mutation-tested — a `sift_down`
  that no-ops at the root, and a `heapify` that starts too shallow, are each caught.
  That exercise found a real gap: the scheduler test as first written passed under
  the `sift_down` mutant, because a three-task heap is too shallow to distinguish a
  working sift from a broken one. It now drains eight scrambled deadlines.

- **`fixed_vector` gains the recoverable half of its mutating API** —
  `try_insert` (four overloads), `try_emplace(pos, ...)`, `try_resize` (two) and
  `try_assign` (two). `insert`/`resize`/`assign` were asserting-only, so code
  sizing a buffer from runtime input — a protocol frame, a sensor burst, a parse
  — had no recovery path short of pre-checking capacity by hand.

  `try_insert` returns `end()` on refusal rather than a `bool`, so a successful
  call still yields the std-shaped iterator to the new element; a successful
  insert can never return `end()`, so the outcomes are distinguishable.

  All of them are all-or-nothing: on refusal the container is byte-for-byte what
  it was. That is why the range overloads require a **forward** iterator — a
  single-pass source cannot be measured without being consumed, so the promise
  could not be kept. The rejection is a `static_assert` naming that reason rather
  than an `enable_if`, because "no matching function" explains nothing.

- **`api-contract` CI job** (`tools/check_api_contract.py`) enforces the two
  mechanical halves of §9: every `try_*` is `METL_NODISCARD` (R3), and `try_` is
  reserved for recoverable forms (R2), with a reasoned allowlist for the bools
  that answer a question instead of reporting a failure (`erase`, `contains`, …).
  It ships a `--self-test` canary — a gate that cannot fail is not a gate — and
  the job additionally compiles `forward_iterator_contract.cpp` both ways,
  requiring the single-pass arm to fail, the same shape as `handle-atomics`.

- **`fixed_string` gains asserting `assign`/`append`**, completing the pair for
  the names freed up by the renames above.

### Fixed

- **`fixed_vector::insert(pos, n, value)` could overflow its own bounds check.**
  The precondition was written `size_ + n <= Capacity`, which wraps for a large
  `n` and then passes. It is now a subtraction. Covered by a test that passes
  `SIZE_MAX`.

- **`flat_map` and `flat_set` gain the six relational operators.** They had
  **none** — `std::map` and `std::set` have all six, so two of these could not be
  compared at all, not even for equality. Cross-capacity like `fixed_vector`'s
  and `fixed_string`'s: two containers holding the same entries compare equal
  whatever their declared capacities, because capacity is a storage decision
  rather than part of the value. Ordering is lexicographic over the entry
  sequence, key before value for the map.
  The comparator type must match, and that restriction is deliberate: `Compare`
  determines the order entries are stored in, so a `flat_map<K, V, less>` and a
  `flat_map<K, V, greater>` holding identical entries hold them in opposite
  sequences — comparing the two would report a difference that describes the
  comparators rather than the contents.

- **`ring_buffer` and `fixed_deque` are iterable.** Neither had `begin()`/`end()`
  at all, which made the ordinary embedded job — drain a telemetry ring, walk a
  deque — impossible without an index loop, and left them the only fixed-capacity
  sequence containers in the library you could not use with a range-`for` or a
  standard algorithm. Both now expose `begin`/`end`/`cbegin`/`cend` plus the
  reverse forms, from a shared **random-access** iterator on `detail::ring_core`
  so the two cannot drift apart.
  The iterator holds a **logical index**, not a `T*`: a ring's elements are not
  contiguous, so pointer arithmetic over the storage array walks out of the live
  range and into unconstructed slots as soon as the buffer wraps. Indices go
  through the container's existing `physical_index` mapping, so there is one
  mapping rather than two that can disagree. Random access rather than
  bidirectional because the underlying `at()` is already O(1) — the stronger
  category costs nothing and lets algorithms that need it work. A mutable
  iterator converts to a `const_iterator`; the reverse is rejected, and a
  `static_assert` in the tests pins that.

- **The test suite now runs on emulated Cortex-M0/M3/M4/M7 (`qemu-conformance`),
  and `irq_lock` is verified against a real interrupt.** Until now the only thing
  executed on an MCU was one smoke program covering 7 of 56 headers; everything
  else was compile-and-link only. 66 of the 75 host tests now execute on target,
  with 9 deny-listed for stated reasons (threads, forked death tests, tests that
  deliberately `throw`, and one finding below). Deny-list rather than a curated
  runner, so a new test gets target execution by default.
  `irq_lock` was the sharpest gap: `docs/SCOPE.md` calls it the correct lock
  between an ISR and the main loop, which is a claim about *behaviour*, and
  nothing executed it. It now fires a real SysTick interrupt and observes that
  the handler does **not** run while the lock is held — after first checking that
  it *does* run when the lock is not held, so the result cannot be satisfied by an
  interrupt that never fired. Also covered: ticks resume after unlock,
  `guarded<>` holds the mask across a whole body, and an inner release does not
  unmask while an outer lock is held (the blanket-`cpsie i` bug the save/restore
  design exists to prevent).
  **Finding:** `metl::atomic_ref<T>` with an 8-byte `T` does not **link** on
  ARMv7-M — it lowers to `__atomic_load_8`/`__atomic_store_8` and bare-metal
  toolchains ship no libatomic. Not a compile error, an undefined reference, so
  the header could not have shown it. `atomic_ref.hpp` now warns.
  **Also corrected:** `lock_test` asserted `!has_irq_masking` unconditionally —
  true on a host, wrong on Cortex-M. The target run exposed it.
  M3/M4/M7 run 66 tests each. The **Cortex-M0 leg additionally asserts the
  capability gates**: `mpmc_queue`, `atomic_handle` and the atomic-refcounted
  `intrusive_ptr` must *fail to compile* there, and the job fails if one of them
  builds — a gate that cannot be observed rejecting is not a gate. (M0 runs an
  ARMv6-M build on an ARMv7-M core, since QEMU has no M0 MPS2 board; that proves
  the M0 *build* runs, not that an M0 *core* runs it, and `irq_masking_test`
  skips itself there because ARMv6-M has no VTOR rather than passing falsely.)

### Fixed

- **`metl::intrusive_ref_counter<Derived, refcount_kind::atomic>` now fails with
  a `static_assert` instead of a link error on ARMv6-M.** Cortex-M0/M0+ has no
  lock-free read-modify-write, so GCC emits `__atomic_fetch_add_4` /
  `__atomic_fetch_sub_4` and a bare-metal toolchain ships no libatomic. M3 and up
  inline it with `LDREX`/`STREX`, which is why nothing had noticed. What a user
  got was `undefined reference to __atomic_fetch_add_4` pointing into a mangled
  symbol inside `intrusive_ptr::reset` — true and useless. The assert now names
  the constraint and the alternative: `refcount_kind::non_atomic` plus
  `metl::guarded<..., metl::irq_lock>` around ISR-shared access, because on a
  single-core MCU masking interrupts is what makes that safe, not an atomic
  counter. Found by the Cortex-M0 conformance leg.

### Changed

- **CRC-8/16/32 now use a nibble table by default (`METL_CRC_TABLE`).** The
  benchmark added in #26 measured `crc32` at roughly **8 ns per byte** — a
  bit-at-a-time loop, eight shift-and-conditional-xor steps per byte. Two lookups
  from a 16-entry table replace them.
  **Measured, arm64 host:** 1 KiB of `crc32` went 7.68 µs → 4.42 µs, i.e.
  **1.74×** (less than the 4× the step count suggests — a data-dependent load is
  worth less against an out-of-order core's shift/xor chain than it is on an
  in-order MCU, where the win should be larger; that expectation is *not*
  measured here). Code size: **+64 bytes, exactly the table** — the surrounding
  code shrank enough to offset the rest (84 → 148 bytes for a `crc32` TU at
  `-Os`). Per width the table costs 16 bytes (CRC-8), 32 (CRC-16), 64 (CRC-32),
  and only for widths a program actually uses.
  Set `-DMETL_CRC_TABLE=0` to restore the previous table-free implementation on a
  flash-starved target. **Results are byte-for-byte identical either way**, and a
  new test pins that rather than assuming it: it walks every input byte against a
  wide spread of starting register values for all three widths, comparing against
  a bitwise reference held in the test (duplicated deliberately — calling into the
  library would let a change that broke both paths alike pass). A 256-entry byte
  table would be faster again but costs 1 KiB for CRC-32 alone, a poor trade on
  the parts this library targets; not offered until someone has the use case.

### Added

- **`metl::mpmc_queue` — bounded lock-free multi-producer / multi-consumer queue
  (Tier 1).** Sequence-number scheme (Vyukov): each slot carries a counter saying
  whose turn it is, so producers and consumers can distinguish "ready for me"
  from "someone got there first" with a plain single-word CAS — no double-width
  CAS, and no ABA window, because the counters only move forward.
  **Capability-gated** on `std::atomic<std::size_t>::is_always_lock_free`;
  ARMv6-M (Cortex-M0/M0+) has no CAS, so the `static_assert` fires rather than
  degrading to a lock. The fallback SCOPE.md promised for that target is now a
  real type: `guarded<static_message_queue<T, N>, irq_lock>`, from the previous
  release entry. The capability probe and the `handle-atomics` CI job were
  extended to cover it — a target where handle atomics were lock-free but
  `size_t`'s were not would otherwise only surface at a user's build.
  **Progress guarantee: lock-free, not wait-free** — a thread can lose the
  compare-exchange arbitrarily often — which under `docs/SCOPE.md` §1 restricts
  it to multi-core use and rules out ISR↔main-loop sharing on a single core.
  **It does not scale with thread count; it degrades.** All producers contend on
  one counter and all consumers on another, so more threads means more contention
  on a single word, not more parallelism. Measured (arm64 host, one machine):
  47 Mops/s at 1×1, 6.8 at 2×2, 3.5 at 4×4; uncontended round trip ~7.5 ns
  against ~5.6 ns for `spsc_queue`. The header says plainly to **prefer
  `spsc_queue` when the roles are fixed**, and `bench/bench_mpmc.cpp` is there to
  re-check the claim.

- **Micro-benchmarks (`bench/`) + a `bench-smoke` CI job.** `metl_cc_benchmark`
  had never built anything: it `return()`ed silently whenever
  `benchmark::benchmark` was absent, which was always. It now builds for real,
  and three suites ship with it — containers and lookup paths, `object_pool` vs
  `handle_pool`, and `spsc_queue` throughput including the two-thread case.
  **Deviation from the original plan:** built on a dependency-free in-repo harness
  (`bench/metl_bench.hpp`) rather than google/benchmark, which would have been
  this repo's first external dependency and would cost CI a network fetch plus a
  framework build — the same call already made in choosing `tests/metl_check.hpp`
  over gtest. The harness auto-tunes the iteration count, then reports the
  **median of N repetitions with the min/max spread**, because a single number
  from a single run invites conclusions the measurement cannot support.
  The CI job runs everything with `--quick` and is explicitly **not** a
  performance gate: a threshold on a shared runner either fires spuriously or is
  loose enough never to fire.
  **First finding:** `handle_pool` is not universally faster than `object_pool`.
  At capacity 4 the linear scan wins (2.8 ns vs 4.4 ns); the gap reverses by
  capacity 64 (24.9 ns vs 4.2 ns) and widens at 1024 (37.8 ns vs 5.6 ns).
  Handle resolution — the use-after-free check — costs about 0.9 ns. The table is
  now in the `handle_pool` header so the choice is made on the property needed
  rather than on asymptotics alone.

- **`metl/lock.hpp` — `irq_lock`, `null_lock`, `scoped_lock`, `guarded<T, Lock>`.**
  The roadmap called for retrofitting a lock policy onto the existing concurrency
  types; that was rejected on implementation and the reasoning is recorded in
  `docs/SCOPE.md` §6. **A container that locks each operation cannot make a
  compound operation atomic** — `if (!q.full()) q.push(x)` is still a race when
  both calls lock individually — so per-operation locking buys the *appearance*
  of thread safety at the price of a hidden cost in every call and a doubled API
  surface on every container. The standard library, Abseil and Folly all leave
  containers unsynchronised and offer a wrapper instead.
  `guarded<T, Lock>` is that wrapper: it owns the value and hands it out only
  inside a critical section, so one lock spans exactly as many operations as the
  invariant requires. There is no `get()` — an escape hatch would make it
  decorative. **No existing type changed.**
  `irq_lock` masks interrupts by **saving and restoring `PRIMASK`**, never by
  blanket-enabling: an `unlock()` that simply enabled interrupts would re-enable
  them inside a caller's own critical section that had deliberately disabled
  them, a classic and hard-to-find embedded bug. The saved state travels with the
  guard rather than the lock, so critical sections nest and the policy costs zero
  bytes (`sizeof(guarded<T, Lock>) == sizeof(T)`, pinned by a test and a
  freestanding `static_assert`). Real on ARM Cortex-M; elsewhere it degrades to a
  compiler barrier and provides **no** mutual exclusion — check
  `metl::has_irq_masking` / `METL_HAS_IRQ_MASKING`. The PRIMASK inline asm was
  verified to assemble on ARMv6-M, ARMv7-M and ARMv7E-M, and the freestanding
  smoke TU takes its address so `arm-cross` assembles it for real.
  **No `spin_lock`**, deliberately: on a single-core target a spinlock between an
  ISR and the main loop always deadlocks, and single- versus multi-core is not
  detectable at compile time, so — unlike every other capability here — misuse
  could not be turned into a compile error.

### Changed

- **`spsc_queue` caches the other side's index (DPDK/Folly-style).** Each side
  kept reading the other's atomic index on every operation, so every push touched
  the consumer's cache line and every pop touched the producer's — the classic
  ping-pong the cache-line alignment was already trying to avoid. Now the
  producer decides from a private copy of the consumer index and reloads the real
  one only when that copy says "full" (and mirror-image for the consumer). The
  copy is stale-but-conservative, so it can only ever be pessimistic; semantics
  are unchanged. **Measured 1.7×–4.9× throughput (median ~2.4×)** across six
  interleaved runs of a two-thread benchmark, and **zero size cost**:
  `sizeof(spsc_queue<uint32_t, 16>)` is 192 bytes before and after, because the
  cached copies fit in padding the cache-line alignment had already created — so
  it is free on an MCU too, not merely harmless. A dedicated regression test
  covers the refresh paths at the full/empty boundaries and across the ring wrap;
  it was mutation-checked (dropping either refresh, or an off-by-one in either
  authoritative check, all fail it).

### Added

- **`metl/wait.hpp` — `cpu_relax()`, `wait_for_event()`, `send_event()`.** Two
  different things, kept apart on purpose. `cpu_relax()` is a hint *inside a spin
  loop* (`PAUSE` on x86, `YIELD` on ARM, Zihintpause `PAUSE` on RISC-V, compiler
  barrier elsewhere); it never sleeps. `wait_for_event()` **stops the core**
  until an event arrives (ARM `WFE`, woken by an interrupt or another core's
  `SEV`), which is the real idle idiom on a microcontroller — a Cortex-M spinning
  on `cpu_relax()` draws the same current as a busy loop, because the `YIELD`
  ARMv7-M defines as a spin hint is permitted to be, and in practice is, a `NOP`.
  Giving both behaviours one name would be wrong on every target, so the caller
  chooses. Instruction emission was verified per target rather than assumed
  (`yield`/`wfe`/`sev` on ARM, `pause` on x86-64), and the freestanding smoke TU
  takes their addresses so the inline asm is actually assembled for Cortex-M.
  Documented limits: `wait_for_event()` must be called in a condition re-checking
  loop (it can return spuriously, and the event register is sticky), its progress
  guarantee is *blocking, bounded only if a wakeup is guaranteed*, and it must not
  be used inside an ISR on a single-core target.
- **`metl::compiler_barrier()`** in `register_access.hpp`, alongside the existing
  hardware fences: stops the optimizer reordering across a point while emitting
  no instruction. The right tool between a core and an ISR or signal handler on
  that same core; explicitly documented as **not** sufficient across cores or
  against DMA/peripherals.
- **`METL_PREFETCH(addr)`** in `optimization.hpp` — a pure hint that never faults
  (including on a null address, which the test pins) and collapses to nothing
  where the compiler has no prefetch builtin.

- **`metl::atomic_handle` — lock-free atomic cell for a `versioned_handle`
  (Tier 1).** This is the payoff of packing `{
  index, generation}` into one word:
  a lock-free free-list needs its head to carry a counter so a compare-exchange
  cannot be fooled by a slot freed and re-allocated in the interim (ABA), and the
  usual answers are a double-width CAS (64-bit only, `cmpxchg16b`/`CASP`) or
  stuffing a counter into a pointer's spare bits (breaks under AArch64 PAC/MTE,
  x86-64 LA57/LAM). A handle needs neither — the counter is already in the word,
  and the word is 32 bits, so a **plain single-word CAS is ABA-safe on a 32-bit
  MCU**. Provides `load`/`store`/`exchange`/`compare_exchange_{
  weak, strong}` with
  explicit memory orders; each operation is wait-free and bounded, while a
  caller's retry loop is lock-free (which is why it must not be used for
  ISR↔main-loop synchronisation on a single core — mask interrupts there).
  **Capability-gated:** instantiating requires `is_always_lock_free` for the
  packed type, i.e. a hardware CAS. ARMv7-M and up have `LDREX`/`STREX`; ARMv6-M
  (Cortex-M0/M0+) has none, so the `static_assert` fires instead of silently
  degrading to a lock — a lock-free algorithm that quietly becomes lock-based has
  different progress guarantees, and METL states progress guarantees. Branch on
  `metl::has_lock_free_handle_atomic_v<Handle>` at compile time. Including the
  header is safe on every target; only instantiation is gated.
  The new **`handle-atomics` CI job** keeps that claim honest per
  `docs/SCOPE.md` §3: for Cortex-M0/M3/M4/M7 it asserts the capability matches
  what the matrix declares, *and* that the opposite expectation fails to
  compile — so a toolchain change that moves a target across the line fails the
  build rather than changing METL's progress guarantees silently.

- **`metl::versioned_handle` + `metl::handle_pool` — generation-tagged slot
  handles.** A `versioned_handle` is `{
  index, generation}` packed into one
  unsigned integer (32 bits by default: 16-bit index + 16-bit generation),
  trivially copyable, with every operation wait-free and bounded.
  `handle_pool<T, Capacity>` is the pool that issues and validates them, and it
  improves on `object_pool` in two ways that fall straight out of dropping the
  raw pointer: **use-after-free is detected rather than undefined** (a stale
  handle resolves to `nullptr`, and a double destroy returns `false`), and
  **allocation is O(1)** via an intrusive index free-list where
  `object_pool::try_emplace` linearly scans. Handles are tagged with the pool
  type, so mixing handles between pools is a compile error.
  *Why a handle and not a tagged pointer:* alignment tagging yields ~3 bits,
  which is a flag and not a counter; upper-bit packing yields ~16 but assumes the
  top of a pointer belongs to software, which is decreasingly true (AArch64 PAC
  signs the upper bits, MTE claims 56–59, x86-64 LA57 leaves seven, Intel LAM /
  AMD UAI give them hardware semantics, HWASAN uses the top byte). A handle
  assumes nothing about pointer representation, carries a full-width generation
  counter, and is small enough that the atomic form fits a single-word CAS on a
  32-bit MCU. Documented limit: generations repeat after `2^(8*sizeof(GenT))-1`
  destroy cycles on the same slot (65535 with the default counter); widen `GenT`
  when handles are held for unbounded periods.
  The atomic form is a follow-up — it requires a single-word CAS, which
  Cortex-M0 lacks, making it Tier 1 under `docs/SCOPE.md` and therefore due to
  arrive with its own capability trait and CI job.

- **`docs/SCOPE.md` — invariant-based scope policy + roadmap.** METL's inclusion
  test is now stated as five invariants (no heap; no exceptions/RTTI;
  deterministic, i.e. bounded worst-case; header-only C++17; self-contained
  headers) rather than a target list: keep all five and a contribution is in
  scope whatever the topic, break one and it is out however embedded it sounds
  (a heap-fallback `small_vector` is the canonical permanent rejection). Adds a
  progress-guarantee vocabulary for the determinism invariant (wait-free bounded
  / lock-free / blocking bounded; blocking-unbounded is not acceptable), the
  Tier 0/1/2 definitions with the rule **a tier and its CI job arrive in the same
  PR**, an experimental area (`metl::exp::` / `metl/exp/`, outside the umbrella
  and outside the stability promise), and the roadmap.
- **`invariants` CI job + `tools/check_invariants.py` — machine-checked no-heap /
  no-exceptions / no-RTTI gate.** Links a stdio-free probe
  (`tests/embedded/invariant_probe.cpp`) for Cortex-M0/M3/M4/M7 against
  newlib-nano and audits the resulting image's **symbol table** with `nm`; any
  `malloc`/`free`/`sbrk`/`operator new`/`__cxa_throw`/`_Unwind_*`/RTTI symbol
  fails the build. A symbol audit rather than linker poisoning, because the
  poisoned-`operator new` trick depends on `--gc-sections` behaviour and answers
  differently under GNU ld, lld and IAR — and because reading the final symbol
  table proves all three properties in one pass. The image is linked but never
  executed, so the gate needs no emulator or semihosting (and must not use
  `--specs=rdimon.specs`, whose crt0 sets up the heap via `SYS_HEAPINFO`).
  `tests/embedded/invariant_canary.cpp` is a mandatory negative control that must
  fail the audit — a gate that cannot fail is not a gate.
  **First finding, worth knowing if you target newlib:** `METL_ASSERT` /
  `METL_HARDEN` end in `std::abort()` unconditionally, newlib's `abort()` calls
  `raise()`, and newlib's signal machinery allocates its handler table with
  `_malloc_r` — so on newlib, any image containing a METL assert transitively
  links `malloc` and `_sbrk`. This is a property of newlib rather than of METL
  (the probe's object file references nothing but `abort`), and the fix is the
  one bare-metal users already apply: supply your own `abort()` alongside `_exit`
  and the other stubs, as `tests/embedded/invariant_probe.cpp` now does.

- **`METL_HARDENING` runtime-check levels + always-on `METL_HARDEN` floor.** A
  consumer-controllable hardening knob modeled on libc++'s
  `_LIBCPP_HARDENING_MODE` and Abseil's `ABSL_HARDENING_ASSERT`:
  `METL_HARDENING` ∈ `NONE` (0) / `FAST` (1) / `DEBUG` (2), defaulting to `DEBUG`
  for debug builds (`METL_DEBUG` or `!NDEBUG`) and `FAST` for release, overridable
  via `-DMETL_HARDENING=<0|1|2>` independent of the consumer's own `NDEBUG`.
  **metl stays checked-by-default**: ordinary preconditions (`METL_ASSERT` —
  bounds, non-empty, capacity, allocator overflow) remain on in release and are
  compiled out only at `NONE`; `NONE` is an explicit opt-in for maximum
  performance, not the default. The new **`METL_HARDEN`** macro is a security
  floor that is *never* stripped (even at `NONE`) — reserved for defense-in-depth
  guards whose failure would be a wild out-of-bounds write. `METL_DASSERT`
  remains the debug-only tier for genuinely expensive checks. **ODR note:**
  `METL_HARDENING` must be uniform across all TUs of a program (same constraint as
  `NDEBUG`/`_LIBCPP_HARDENING_MODE`); documented at `config.hpp`.
- **`metl_cc_test(... INCLUDES ...)`** — the Bazel-style test rule now accepts an
  `INCLUDES` attribute (mirroring `metl_cc_library`), used to put the shared
  `tests/metl_check.hpp` helper on every test's include path after the test-suite
  reorganization.
- **New regression / hardening tests.** `variant_selfassign`
  (converting-assign self-aliasing + in-place assignment), `arena_throwing_ctor`
  (exception-safety of the destructor record), `object_pool_foreign_ptr`
  (unrelated-pointer membership test), `harden_floor_none` (a forked death test
  proving `METL_HARDEN` still aborts at `METL_HARDENING_NONE`), and
  `hardening_{
  none, fast, debug}` (each pins a level and checks which of
  `METL_ASSERT`/`METL_DASSERT`/`METL_HARDEN` fire).
- **Fuzzing harnesses (libFuzzer, ASan+UBSan) + a blocking CI fuzz-smoke job.**
  Five `LLVMFuzzerTestOneInput` harnesses under `fuzz/`
  (`fuzz_fixed_string`, `fuzz_flat_map`, `fuzz_static_unordered_map`,
  `fuzz_allocators`, `fuzz_crc`) drive the targets with the fuzz bytes and are
  built with `-fsanitize=fuzzer,address,undefined` behind a new Clang-only,
  default-OFF CMake option `METL_BUILD_FUZZERS` (a non-clang or option-off
  configure is unaffected; default host/arm/sanitizer builds are untouched).
  Crucially, the harnesses respect metl's assert-based **contract**: metl
  containers abort on precondition violations (push past capacity, pop empty,
  OOB index), so the harnesses perform **only contract-valid operations** —
  `try_*` variants, `size()/capacity()` checks before any asserting call, and
  `% size()`-bounded indices — treating the input as an opcode stream. This
  makes any ASan/UBSan finding (heap/stack OOB, UB, use-after-poison, leak,
  uninitialized read) a genuine defect rather than a by-design abort.
  `fuzz_crc` also differential-checks overload agreement and the
  streaming/resumability property (a mismatch would be a real CRC bug). A new
  blocking `fuzz-smoke` CI job (`needs: preflight`) builds the harnesses and
  runs each for a bounded time (`-max_total_time=25`) against a tiny seed corpus
  under `fuzz/corpus/`, failing on any crash/leak/timeout. No library defect was
  found (200k+ runs per target clean); one over-strict harness invariant
  (`fixed_string` `strlen == size`, false by design for embedded NULs) was fixed
  during bring-up to `strlen <= size`.
- **ClusterFuzzLite continuous fuzzing (OSS-Fuzz tech, no upstream
  registration).** `.clusterfuzzlite/` (`Dockerfile`, `build.sh`, `project.yaml`)
  plus non-blocking `cflite-pr` (per-PR, code-change mode) and `cflite-batch`
  (scheduled) GitHub Actions workflows run the OSS-Fuzz toolchain directly in
  CI. The `build.sh`/`Dockerfile` are OSS-Fuzz-compatible, so upstream
  google/oss-fuzz registration remains a drop-in follow-up. These workflows
  are `continue-on-error` (non-blocking); the blocking, always-green memory-safety gate is the in-repo `fuzz-smoke` job.
- **`SECURITY.md` — vulnerability disclosure policy.** How to report privately
  (GitHub security advisory), supported versions, response expectations, and a
  clear statement that an abort from a documented precondition violation is
  contractually correct (use `try_*`) — while a memory-safety failure reachable
  through a contract-valid API is a reportable security issue.
- **Per-symbol Doxygen API documentation across all public headers.** Every
  public class/struct in `include/metl/` (plus `coro/` and the public-facing
  `detail/construct.hpp`) now carries a `///` brief and a short contract note
  (fixed capacity, no heap allocation, thread-safety where relevant); key
  members and free functions document `@param`/`@tparam`/`@return`/`@pre` where
  non-obvious. The non-standard, easy-to-trip contracts are surfaced with
  `@warning`/`@note` at the symbols themselves: `at()`/`value()`/`error()` and
  `variant` `get<>()`/`visit()` **assert (abort by default), they do not throw**
  the corresponding `std::` exceptions; `flat_map`/`flat_set`
  `operator[]`/`at()` are **positional index accessors, not key lookup** (use
  `find()`/`nth()`); `function_ref` **rejects rvalue callables** (dangling
  prevention); the failed-assert/`panic` path is **`[[noreturn]]`** even with a
  user handler; `static_message_queue` is **single-threaded / not ISR-safe**
  (use `spsc_queue`); fixed-capacity overflow asserts while the `try_*` variants
  return `false`. Additive only — no API, signature, or behavior change; the
  strict `docs` job (`WARN_AS_ERROR=FAIL_ON_WARNINGS`) builds clean.
- **Zephyr module support.** metl is now consumable as a header-only
  [Zephyr module](https://docs.zephyrproject.org/latest/develop/modules.html):
  `zephyr/module.yml` (manifest) plus a minimal `zephyr/CMakeLists.txt` +
  `zephyr/Kconfig` shim expose metl's `include/` to Zephyr applications
  (interface-only — no sources compiled into the RTOS image). Applications opt
  in with `CONFIG_METL=y`. A runnable sample lives under
  `samples/zephyr/metl_hello/` (`CMakeLists.txt`, `prj.conf`, `src/main.cpp`,
  `sample.yaml`) exercising `fixed_vector` + `expected` + `span` on
  `qemu_cortex_m3` / `native_sim`. A new `zephyr` CI job builds the sample in
  the official Zephyr CI Docker image and runs it under QEMU via twister,
  asserting a success sentinel. See the README "Zephyr" section.
- **ESP-IDF component support (ESP32).** metl is now consumable as a header-only
  [ESP-IDF component](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/build-system.html):
  `components/metl/CMakeLists.txt` registers metl's `include/` via
  `idf_component_register(INCLUDE_DIRS ...)` with no `SRCS` (interface-only —
  nothing compiled into the image), and `components/metl/idf_component.yml` is a
  manifest for the IDF Component Manager. A consumer declares `REQUIRES metl` to
  get `<metl/...>` on its include path. A runnable sample lives under
  `samples/esp-idf/metl_hello/` (top-level `CMakeLists.txt` wiring
  `EXTRA_COMPONENT_DIRS` → this repo's `components/`, `main/CMakeLists.txt`
  with `REQUIRES metl`, and `main/main.cpp`) exercising `fixed_vector` +
  `expected` + `span` in `app_main()`. A new **non-blocking** `esp-idf` CI job
  (`continue-on-error: true`, matching the `zephyr` pattern) uses the official
  `espressif/esp-idf-ci-action` to `idf.py build` the sample for **`esp32`
  (Xtensa)** and **`esp32c3` (RISC-V)** in the pinned `espressif/idf:v5.3.3`
  Docker image — the Xtensa target adds a compiler frontend not covered by any
  other job. Provisional (non-blocking) until the Docker build wiring is
  validated green. See the README "ESP-IDF (ESP32)" and "Platform support
  matrix" sections.
- **Platform support matrix (README).** New "Platform support matrix" section
  enumerating CI-verified coverage (host gcc/clang/MSVC × Debug/Release/
  MinSizeRel/LTO, ASan/UBSan/TSan, ARM Cortex-M gcc+clang, RISC-V rv64, Xtensa
  ESP32 [provisional], PowerPC64 big-endian run, newlib-nano link, picolibc +
  QEMU run, Zephyr module [provisional], ESP-IDF component [provisional]) versus
  documented-only toolchains that are not automatically verified (IAR EWARM —
  proprietary, no free public CI; ARM Compiler 6 — LLVM-based, partially proxied
  by the `arm-cross-clang` job).
- **Portable attribute layer (`metl/attributes.hpp`, abseil `attributes.h`
  style):** `__has_cpp_attribute`/`__has_attribute`-gated macros with empty
  fallbacks, so applying one is always safe (honored or a no-op). Consolidates
  `METL_NODISCARD` and adds `METL_NORETURN`, `METL_ALWAYS_INLINE`,
  `METL_MAYBE_UNUSED`, `METL_DEPRECATED(msg)`, `METL_LIFETIME_BOUND`
  (`[[clang::lifetimebound]]`), `METL_CONST_INIT`
  (`constinit` / `[[clang::require_constant_initialization]]`), and
  `METL_ATTRIBUTE_TRIVIAL_ABI` (`[[clang::trivial_abi]]`). `compiler.hpp`
  includes it so every current include site keeps `METL_NODISCARD`.
- **Optimization hints (`metl/optimization.hpp`, abseil `optimization.h`
  style):** `METL_PREDICT_TRUE`/`METL_PREDICT_FALSE` (`__builtin_expect`,
  identity fallback), `METL_ASSUME(cond)`, `METL_CACHELINE_SIZE`, and
  `METL_CACHELINE_ALIGNED` (portable `alignas`).
- **Feature detection (`compiler.hpp`, abseil `config.h` style):**
  `METL_HAVE_BUILTIN(x)`, `METL_HAVE_FEATURE(x)`, `METL_HAVE_INCLUDE(x)` wrappers
  with safe `0` fallbacks so they are always valid in `#if`.
- **`METL_DASSERT`** — a debug-only assertion (DCHECK) alongside the always-on,
  hardened `METL_ASSERT`. Active when `!NDEBUG` or `METL_DEBUG`; otherwise
  evaluates its expression only in an unevaluated context (no side effects, no
  unused warnings). `METL_ASSERT` is never downgraded to `METL_DASSERT`.

### Changed

- **Anti-pattern cleanup (follow-up).** Removed the duplicate feature-detection
  macro `METL_HAVE_BUILTIN` (a byte-for-byte copy of `METL_HAS_BUILTIN`); its one
  use now spells `METL_HAS_BUILTIN`. `metl::aligned_storage_t<T>` now aliases
  metl's own `storage_for<T>` instead of the C++23-deprecated
  `std::aligned_storage`. CI: the Zephyr `west build` structural gate is now
  **blocking** (was entirely non-blocking); only the QEMU twister *run* keeps a
  step-level `continue-on-error` for harness flakiness.
- **Test suite grouped into subdirectories.** `tests/*_test.cpp` moved into
  `tests/{containers,memory,sync,vocab,bits,control,core}/` for navigation; the
  freestanding `embedded_smoke.cpp` moved under `tests/embedded/`. Registration
  stays an explicit list (not a glob) to match the Bazel-style `metl_cc_*` rules —
  sources are enumerated, reviewable, and reproducible. No test was dropped
  (`git mv` preserves history).
- **CI robustness (follow-up to the reorg).** The freestanding cross jobs that
  compile test sources directly (outside CMake) now reference them through a
  single `env:` source of truth instead of hard-coded paths; a workflow-level
  `defaults.run.shell: bash` fixes container jobs where dash rejected
  `set -o pipefail`; the blocking `fuzz-smoke` gate derives its harness list from
  the built binaries (no longer a hand-maintained list that could silently skip a
  new fuzzer); and a `.pre-commit-config.yaml` pins clang-format 18.1.8 so local
  formatting matches CI. Deeper CI cleanups (cross-job matrix dedup, caching,
  action SHA pinning) were left for later.
- **optional — genuine `constexpr` on C++20:** `metl::optional` now stores its
  value in a union (the active member is named directly, no `std::launder`) and
  routes its object lifetime through the new `metl::detail::construct_at` /
  `destroy_at` helpers (`metl/detail/construct.hpp`), which forward to
  `std::construct_at` / `std::destroy_at` (constant-evaluable since C++20) and
  fall back to placement-new / explicit destruction on C++17. As a result
  `constexpr metl::optional<int> o{42}; static_assert(*o == 42);` is a real
  constant expression on a C++20 toolchain. On C++17 behavior, size, and
  alignment are unchanged. The `const`-qualified `value()` overloads are now
  `constexpr` too. The remaining laundered-storage types
  (`expected`/`variant`/`fixed_vector`/`flat_map`/`flat_set`) carry an honest
  source note that their `constexpr` labels are effective only outside constant
  evaluation; a genuine conversion is deferred.
- **function_ref — dropped the `<memory>` include.** It was pulled in solely
  for `std::addressof` in one constructor; replaced with a tiny local
  `metl::detail::function_ref_addressof` (`__builtin_addressof`, universally
  available on the gcc/clang/MSVC matrix, with the standard operator&-defeating
  fallback). Behavior and API are unchanged; the header is lighter to include.
  The `<functional>` includes in `hash`, `optional`, `flat_map`/`flat_set`,
  `static_unordered_map`/`set`, and `intrusive_ptr` are deliberately kept: they
  back `std::hash` / `std::equal_to` / `std::less` that are genuinely required
  (and, for the map/set defaults, are part of the public type), so trimming them
  would change the API rather than just an include.
- **function_ref / span:** the callable/container/array constructors mark the
  bound referent `METL_LIFETIME_BOUND`, so clang (`-Wdangling`) diagnoses a
  view that would outlive its referent at the call site. This complements the
  existing deleted rvalue-binding overloads; valid lvalue usage is unaffected.
- **assert:** the global assert/panic handler storage is now `METL_CONST_INIT`,
  making its constant initialization explicit and static-init-order-safe (and
  rejecting any future change to dynamic initialization).
- **intrusive_ptr:** applies `METL_ATTRIBUTE_TRIVIAL_ABI` so the single-owner
  pointer is passed/returned in a register and destroyed by the callee, matching
  a raw pointer's calling convention. Observable behavior is unchanged (verified
  under ASan/UBSan).
- **spsc_queue:** the per-role cache-line padding now uses
  `METL_CACHELINE_ALIGNED` / `METL_CACHELINE_SIZE` instead of a hand-rolled
  `alignas(64)` (identical layout).
- **METL_ASSERT:** the failed-check branch is marked `METL_PREDICT_FALSE` so the
  success path stays the straight-line case (behavior unchanged).

### Documentation

- Added `docs/COOKBOOK.md` — task-oriented recipes (fixed-capacity vector,
  key/value lookup with `flat_map`, bounded FIFO, error handling without
  exceptions, per-tick scratch allocators, ISR↔main-loop SPSC queue,
  memory-mapped register access, a small FSM, cooperative protothreads). Each
  snippet mirrors a compiled example. Includes an explicit table of the
  non-standard contracts (`at()`/`value()`/`get()` assert instead of throwing;
  `flat_map::operator[]`/`at` are **positional**, not key lookups; the assert
  path is provably `[[noreturn]]`; `function_ref` rejects rvalue callables).
- Added a `docs/Doxyfile.in`, a CMake `docs` target (`cmake --build build
  --target docs`), and a `docs` CI job that generates HTML API docs from
  `include/metl` and fails on malformed doc comments (undocumented symbols are
  tolerated for now).
- README: linked each module family to its worked example, added a
  "Documentation" section (Cookbook + examples table + Doxygen instructions),
  and called out the non-standard contracts inline.

### Examples

- Added one focused, CI-compiled example per module family, each a
  self-contained `main()` returning 0 with in-program self-checks and built
  under `-Wall -Wextra -Werror -std=c++17`:
  `containers.cpp` (`fixed_vector` + `flat_map` + `ring_buffer`),
  `allocators.cpp` (`arena_allocator` + `monotonic_buffer`),
  `spsc_isr.cpp` (`spsc_queue` ISR↔main-loop pattern),
  `mmio_peripheral.cpp` (`mmio` + `register_access` + `bitfield` driving a fake
  peripheral), `error_handling.cpp` (`expected` + `optional` + `variant`), and
  `coroutine_task.cpp` (`coro/protothread`).
- All examples (new and pre-existing) are now wired into the examples CMake as
  CTest smoke tests and built + run by a new `examples` CI job.

### Fixed

- **variant:** the converting `operator=(T&&)` now assigns in place when the
  active alternative already holds the target type, instead of always routing
  through `emplace()` (which `reset()`-destroyed the active alternative before
  reading the source). Fixes a use-after-destruction for a self-aliasing
  assignment such as `v = get<T>(v)`. Distinct from the earlier copy/move-assign
  exception-safety fix.
- **atomic_ref:** added `static_assert(sizeof(std::atomic<T>) == sizeof(T))` so
  the reinterpret-based backport can never read/write past the referenced object.
  (Requiring size-compatibility, not lock-freedom: `std::atomic_ref` works on
  non-lock-free `T` via an external lock pool, and a stricter lock-free assert
  broke size-compatible-but-not-lock-free targets such as Cortex-M0.) Alignment is
  still enforced at construction; `is_always_lock_free` remains exposed.
- **arena_allocator:** `try_emplace` now constructs the object *before*
  registering its destructor record. The previous order left a record pointing at
  unconstructed storage if `T`'s constructor threw, so a later `rewind`/`reset`
  ran `~T()` on raw memory. Also hard-guards a power-of-two `alignment`.
- **object_pool:** `contains`/`index_of` no longer apply relational operators
  (`<`, `>=`) to an unrelated caller-supplied pointer (UB); the containment test
  now compares integer addresses (`uintptr_t`), with no `<functional>` dependency.
- **static_unordered_map / static_unordered_set / arena_allocator:** the
  defense-in-depth guards that prevent a full-table insert (or a bad alignment)
  from becoming a wild out-of-bounds write now use the always-on `METL_HARDEN`
  instead of `METL_ASSERT`, so the security floor holds even at
  `METL_HARDENING_NONE`.
- **endian:** `endian::native` no longer silently assumes little-endian when the
  byte order can't be detected. `__BYTE_ORDER__` (defined by every supported GCC/Clang
  cross target, big-endian included) remains the authoritative signal; a chain of
  well-known secondary macros (`__BIG_ENDIAN__`, `__ARMEB__`, `__AARCH64EB__`,
  `__MIPSEB__`, … and their LE counterparts) is checked next, and if none resolve the
  header stops with an actionable `#error` instead of guessing little-endian (which
  would miscompile `to_/from_*_endian` on an undetected big-endian target). Now
  exercised by a big-endian (`powerpc64`) CI job.
- **assert:** the failed-assert and panic paths are now provably `[[noreturn]]`.
  After invoking the (customizable) handler, `detail::assertion_failed`,
  `detail::panic_failed`, and `panic` unconditionally `std::abort()`, so a
  user-installed handler that incorrectly returns can no longer fall through
  past a failed precondition into undefined behavior. The customization point is
  unchanged (handlers still receive expression/file/line).
- **function_ref:** rvalue callables are rejected instead of silently binding to
  a temporary that dangles at the end of the full-expression. Following
  `std::function_ref` (P0792), the callable constructor is lvalue-only and the
  rvalue overload is deleted; lvalue callables and function pointers are
  unaffected.
- **fixed_string:** the `const char*` constructor now asserts on overflow rather
  than silently producing an empty string. `assign()` remains the recoverable,
  non-asserting path (returns `false` and leaves the string unchanged).
- **coro/scheduler:** `run_once()` is now reentrancy-safe. It snapshots the set
  of tasks attached at entry and polls exactly that set, skipping any task a
  prior poll detached. A task that `detach()`es (itself or another task) or
  attaches a task from within its `poll()` can no longer shift the underlying
  vector out from under the cached index/size (previously a stale/out-of-bounds
  read). Added `is_attached()`.
- **static_unordered_map:** `emplace(key, value)` now finds an existing key
  first. A duplicate-key `emplace` is a no-op returning the existing element
  (std::unordered_map semantics: it does NOT overwrite), instead of
  double-constructing over the live element and incrementing `size_` twice.
  `construct_at` also hard-guards its index so a full-table insert can never
  reach an out-of-bounds `construct_at(npos, …)`.
- **variant / expected:** cross- and same-state assignment (and
  `expected::swap`) are now exception-safe. A throwing copy/move constructor can
  no longer leave a destroyed member paired with an unchanged discriminant
  (which double-destroyed on the next destructor). `variant` marks itself
  valueless across a throwing same-index reconstruct; `expected` uses the
  std::expected "reinit" pattern (construct into a temporary / restore the old
  member on throw).
- **variant:** comparison operators now compare the active alternative *by
  index* rather than by `get<T>`, so they compile and work for a `variant` with
  duplicate alternative types.
- **mmio:** `mmio_register<T, Address>` static_asserts `Address` is aligned to
  `alignof(T)`, and `mmio_ptr<T>(uintptr_t)` asserts alignment at runtime; a
  misaligned volatile access is undefined behavior. The `mmio_ptr(uintptr_t)`
  constructor is no longer `constexpr` — its only path is an integer→pointer
  `reinterpret_cast`, so a `constexpr` qualifier there was ill-formed (IFNDR).
- **arena_allocator / static_allocator:** size math is now overflow-safe. A huge
  byte/element request that would wrap `size_type` before the bounds check is
  rejected (`nullptr`) instead of overrunning the buffer.
- **hash:** `fnv1a_hash`'s default (raw-object-representation) overload is now
  constrained via `static_assert` to types with
  `has_unique_object_representations`, so it can't silently break the
  hash/equality invariant for padded types, pointers, or floating point.
- **fixed_function / fixed_any_invocable:** the type-erased callable is stored in
  a `mutable` buffer, so the `const` `operator()` invoking a mutable target is
  well-defined rather than mutating a `const` subobject through `const_cast`.
- **intrusive_ptr:** `intrusive_ref_counter<Derived>` now `static_assert`s that
  `Derived` is `final` or has a virtual destructor, since reference-count
  release destroys the object through `Derived`. This makes the "Derived must be
  the most-derived type" contract explicit and rejects the silently-sliced
  deeper-non-virtual-hierarchy case.
- **fsm:** `dispatch()` commits the new state *before* running the transition
  action, so an action that reentrantly dispatches observes the new state and
  can no longer re-fire the transition in progress.

### Changed

- **flat_map / flat_set:** documented that `operator[]` and `at()` are
  **positional** (index into sorted order), NOT key lookups — the opposite of
  `std::map`/`std::set`. Added an explicit `nth()` positional accessor as a
  self-documenting alias; key access remains via `find()` / `contains()` /
  `lower_bound()`. Signatures are unchanged (no API break).
- **static_message_queue:** documented that it is a single-threaded FIFO with
  plain (non-atomic) indices — NOT concurrent and NOT ISR-safe. Use
  `spsc_queue` for interrupt↔main-loop hand-off.

### Testing

- **Release coverage hole closed:** `atomic_ref_test` and `register_access_test`
  used bare `assert()` on locals that were consumed *only* by the assert. Under
  NDEBUG (Release) the asserts — and therefore those checks — compiled out, both
  hiding a real coverage gap and tripping `-Wunused-variable` under `-Werror`.
  Both are migrated to `CHECK` / `CHECK_EQ` from `tests/metl_check.hpp`, so the
  assertions now run in Release too and the variables are always used.
- Added `tests/optional_constexpr_test.cpp`, which proves `metl::optional` is
  constant-evaluable on C++20 (`static_assert`s guarded by
  `#if __cplusplus >= 202002L`, a no-op on the C++17 matrix) and runs a runtime
  smoke everywhere.
- Added `tests/metl_check.hpp` providing `CHECK` / `CHECK_EQ`, which report
  `file:line` and the offending values on failure instead of only an exit code.
  `fixed_vector_test` and `optional_test` migrated as a demonstration.
- Added `tests/spsc_queue_threaded_test.cpp`, a bounded, deterministic
  multi-threaded producer/consumer test for `spsc_queue` and a concurrent
  `atomic_ref` counter, so the ThreadSanitizer CI job validates real
  concurrency.
- Added focused correctness regression tests (all using `CHECK`/`CHECK_EQ`) for
  these fixes: `coro_scheduler_reentrancy`, `static_unordered_map_emplace`,
  `variant_regression`, `expected_regression`, `mmio_regression`,
  `allocator_overflow`, `fixed_function_const`, `fsm_reentrancy`,
  `hash_unique_repr`, and `intrusive_ptr_contract`. Several exercise the fixed
  paths under ASan/UBSan (memory safety) and throwing-constructor rollback.
- Added `tests/fixed_vector_asan_test.cpp`. Under AddressSanitizer it asserts
  the poison boundaries are exact (live elements addressable, tail poisoned, the
  boundary tracking `push_back`/`pop_back`) and that a real read into the
  poisoned tail is trapped (a forked child performs the OOB and is killed). It is
  a trivial pass in non-ASan configurations.

### Build

- **arm-cross code-size visibility** — the `arm-cross` job now also does an
  explicit `MinSizeRel` (`-Os`, NDEBUG) build of the embedded smoke library and
  prints `arm-none-eabi-size` for each Cortex-M target, so per-build binary size
  is visible in the log. Informational only (no hard threshold yet) — the number
  to watch for size regressions.
- **`release-werror` CI job** — builds and tests in `Release`
  (`-DCMAKE_BUILD_TYPE=Release -DMETL_WARNINGS_AS_ERRORS=ON`) with both gcc and
  clang, gating warning hygiene on the optimized/NDEBUG surface that the
  Debug-only sanitizer/arm jobs never see (e.g. asserts and their operands
  compiling out). Added only after the assert-only-variable tests were migrated
  to `CHECK`/`CHECK_EQ`, so it lands green.
- **Embedded / environment validation CI matrix** (mirrors the existing
  `arm-cross` job; existing jobs unchanged):
  - `cmake/riscv-none-elf.cmake` toolchain (analogue of `arm-none-eabi.cmake`) and a
    `riscv-cross` job building the freestanding embedded-smoke library with the
    bare-metal RISC-V GNU toolchain for `rv32imac` (ilp32) and `rv64` (lp64), selected
    via the new `METL_RISCV_ARCH` option. Compile + size only.
  - `arm-cross-clang` job — a second compiler frontend (clang, `--target=arm-none-eabi
    -mcpu=cortex-m4 -ffreestanding -fsyntax-only`) validates the public headers for
    bare-metal ARM, reusing `gcc-arm-none-eabi`'s freestanding libstdc++ headers.
  - `big-endian` job — `powerpc64-linux-gnu` syntax-checks every header big-endian and
    builds + runs `endian_test` under `qemu-user`, exercising `endian.hpp` on a real
    big-endian target.
  - `newlib-link` job — links `tests/embedded/semihost_smoke.cpp` against newlib-nano
    (`--specs=nano.specs --specs=nosys.specs`) for Cortex-M3, proving metl links
    against a real bare-metal libc (link + size, no run).
  - `picolibc-qemu` job — links the same program against picolibc with semihosting
    (`tests/embedded/mps2-an385.ld`) and runs it under `qemu-system-arm -semihosting`,
    asserting a success sentinel — proving metl links *and runs* on a real embedded
    libc. (picolibc + libstdc++ linking is version-sensitive; the `newlib-link` job is
    the guaranteed-green libc-link fallback.)
- Added per-header self-containment and umbrella-completeness checks: the
  `metl_header_self_contained` target compiles one translation unit per public
  header, `cmake/CheckUmbrella.cmake` verifies `metl.hpp` includes every other
  header, both registered with CTest, plus a `header-checks` CI job.
- **fixed_vector:** under AddressSanitizer, the unused-capacity tail
  `[size(), capacity())` of the inline buffer is poisoned (à la
  `absl::InlinedVector`) so an out-of-bounds access past `size()` is trapped even
  though the whole buffer is one object. Mutating operations unpoison the buffer
  while they rearrange elements and re-poison the tail on exit; the destructor
  unpoisons everything so no stale poison outlives the storage. Fully gated on
  ASan detection — a no-op (and still `constexpr`-constructible) otherwise.
- New public headers `metl/attributes.hpp` and `metl/optimization.hpp` added to
  the umbrella, the installed header set, and the self-containment checks. The
  Doxyfile `PREDEFINED` list strips the new attribute macros.

## [0.1.0-alpha1]

Initial pre-alpha snapshot. The library is feature-incomplete and the public
API is subject to change before the 1.0 release.

### Added

Core utilities:

- `metl::span` — non-owning view over a contiguous range (C++20-style backport).
- `metl::optional` — value-or-empty wrapper with P2505 monadic operations
  (`and_then`, `transform`, `or_else`).
- `metl::expected` — value-or-error type, including the `void` value
  specialization.
- `metl::variant` — type-safe tagged union with visitation.
- `metl::in_place_t`, `metl::in_place_type_t`, `metl::in_place_index_t` tag
  types.
- `metl::type_traits` extensions, including `storage_for<T>` aligned storage
  helper.
- `metl::hash` — FNV-1a hashing primitive and `hash_combine` helper.

Containers:

- `metl::fixed_vector` — fixed-capacity contiguous container.
- `metl::fixed_string` — fixed-capacity null-terminated string.
- `metl::fixed_queue`, `metl::fixed_stack`, `metl::fixed_deque` — fixed-capacity
  adapter containers.
- `metl::ring_buffer` — circular buffer over fixed storage.
- `metl::flat_map`, `metl::flat_set` — sorted-vector associative containers.
- `metl::static_unordered_map`, `metl::static_unordered_set` — open-addressed
  hash containers with power-of-two capacity and heterogeneous lookup.

Function objects:

- `metl::fixed_function` — small-buffer-optimized function wrapper, including
  the `noexcept` signature specialization.
- `metl::fixed_any_invocable` — move-only invocable, sibling to `fixed_function`.
- `metl::function_ref` — non-owning callable reference.
- `metl::delegate` — typed callable bound to an object and member function.
- `metl::event_dispatcher` — fixed-capacity multicast dispatcher.

Memory:

- `metl::intrusive_ptr` and CRTP `intrusive_ref_counter` base.
- `metl::arena_allocator` — bump-pointer arena.
- `metl::monotonic_buffer` — monotonic growing buffer over fixed storage.
- `metl::static_allocator` — allocator adapter over user-owned storage.
- `metl::object_pool` — fixed-capacity object pool with freelist.

Concurrency:

- `metl::spsc_queue` — single-producer/single-consumer lock-free queue.
- `metl::static_message_queue` — fixed-capacity message queue.
- `metl::atomic_ref` — non-owning atomic view over an existing object.

Utility:

- `metl::scope_exit` — RAII deferred-action helper.
- `metl::fsm` — table-driven finite state machine.
- `metl::lookup_table` — compile-time lookup table.
- `metl::bit` — bit manipulation helpers.
- `metl::endian` — byte-order utilities.
- `metl::crc8`, `metl::crc16`, `metl::crc32` — CRC primitives.

Embedded:

- `metl::mmio` — memory-mapped I/O accessors.
- `metl::bitfield` — typed bitfield helpers.
- `metl::register_access` — typed register access utilities.

### Changed

- N/A (initial release).

### Build

- CMake build with Bazel-style helper functions
  (`metl_cc_library`, `metl_cc_test`, `metl_cc_binary`, `metl_cc_benchmark`).
- ASAN, UBSAN, and TSAN toggles
  (`METL_ENABLE_ASAN`, `METL_ENABLE_UBSAN`, `METL_ENABLE_TSAN`).
- Install rules and CMake package config export
  (`find_package(metl)` provides `metl::metl`).
- `METL_WARNINGS_AS_ERRORS` toggle to promote warnings to errors.

### Testing

- 42 host test binaries registered with CTest.
- All tests pass under ASAN + UBSAN with `-Werror` enabled.

[Unreleased]: ./
[0.1.0-alpha1]: ./
