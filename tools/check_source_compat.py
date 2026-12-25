#!/usr/bin/env python3
"""Build the previous release's tests against the current headers (#343).

A minor or patch release promises source compatibility: code that compiled
against the last release still compiles, and still means the same thing. The
previous release's own tests and examples are the largest body of such code
there is, so this builds them -- from the last release tag -- with today's
include/ in place of the tag's, and runs them.

A failure is one of two things, and the fix says which:
  * a real break -- a removed overload, a narrowed constraint, a changed
    return type. It needs a major version, or the change needs undoing.
  * an old test that relied on behaviour the library never promised, or that
    asserted a bug since fixed. It goes in EXPECTED_BREAKS with the issue that
    explains it.

The baseline is the newest vX.Y.Z tag reachable from HEAD, other than one on
HEAD itself (release.yml runs this on the tagged commit). EXPECTED_BREAKS is
keyed by that tag, so a new release starts with a clean slate, and an entry for
the current tag that no longer breaks is an error rather than a silent pass.

Usage:
    tools/check_source_compat.py                  # against the last release
    tools/check_source_compat.py --tag v1.2.2     # against another release
    tools/check_source_compat.py --self-test      # prove the check bites
"""

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent

# GCC and clang spelling; this check runs with either, never with MSVC.
DEPRECATION_STAYS_A_WARNING = "-Wno-error=deprecated-declarations"

# The reason shared by every old file that broke when a deprecated type went.
_REMOVED_TYPE = ("it includes or uses static_message_queue or metl::variant, deprecated in 1.15.0 "
                 "and removed by #662 (conformance.hpp registers both for every conformance test)")

# The reason shared by every old file that used the pointer-returning find.
_FIND_ITERATOR = ("it uses find's result as a pointer (compares it with nullptr, tests it as a bool, "
                  "or dereferences it to the mapped value), calls find_iterator, or calls "
                  "lookup_table::find; #162 makes find return an iterator on the four associative "
                  "containers, as std's does, and names the pointer form find_value (#641)")
# The reason shared by every old file that used the bool-returning inserts.
_INSERT_PAIR = ("it uses the associative try_emplace or try_insert_or_assign result as a bool, or "
                "emplace's as a reference; #162 makes try_emplace, emplace and try_insert_or_assign "
                "return std::pair<iterator, bool> as std's do, so 'present' and 'full' stay apart")
# An old file that does both.
_FIND_AND_INSERT = _FIND_ITERATOR + "; and " + _INSERT_PAIR
# fixed_vector's positional try_ forms (#161).
_TRY_INSERT_BOOL = ("it compares fixed_vector::try_insert or positional try_emplace with end(); #161 "
                    "makes them return bool, as every sequence try_ form does, because an empty insert "
                    "at end() succeeded and returned end() too")

# The #164 API breaks, one reason per surface an old file touched.
_MONOTONIC_NOCOPY = ("it copies a monotonic_buffer; #165 deletes its copy and move, because a copy "
                     "duplicated the bytes while every pointer handed out still pointed into the source")
_TYPED_DETACH = ("it passes a pointer to scheduler::detach or is_attached; #164 makes them take the "
                 "task, because a pointer named another address than attach_stepper stored for a "
                 "task whose stepper base was not first, and detach returned false; the pointer forms "
                 "are detach_raw and is_attached_raw")
_LISTENER_ID = ("it builds an event_dispatcher::listener_id from an integer or reads its value; #164 "
                "makes the id opaque, so only the dispatcher issues one")
_SUBSCRIBE_ID = ("it uses event_dispatcher::subscribe's result as an optional; #155 makes subscribe "
                 "the asserting form, returning the listener_id, and try_subscribe keeps the optional")
_TRY_ASSIGN = ("it calls fixed_function or fixed_any_invocable::try_assign; #164 rejects an oversized "
               "callable at compile time, removes try_assign and adds fits<F>")
_OVERSIZED_CALLABLE = ("it stores a callable larger than Capacity and expects an assert; #164 makes that "
                       "a compile error")

# The #167 breaks.
_C_STRING = ("it hashes a char* or const char*; #167 refuses a char pointer in fnv1a_hash and the CRCs, "
             "because the NUL scan reads past an unterminated buffer")
_BITFIELD_CONSTANT = ("it checks in a constant expression that bitfield::encode masks a value wider than "
                      "the field; #167 makes a too-wide constant value a compile error (it is still masked "
                      "at run time)")

_VERSION_HEADER = ("it uses metl::version from <metl/version.hpp>, which #168 removes: the version is "
                   "spelled once, as METL_VERSION_* in detail/abi.hpp, which metl::version_* in config.hpp repeat")
_CHAINED = ("it asserts how the unordered containers were built before #699: twice as many slots as "
            "elements, and a table rebuilt in place")
_HOME_BUCKET = ("its conformance.hpp calls metl::detail::compute_bucket_count, which is not public (README "
                "Status: metl::detail is not covered) and which #699 removed")
# {tag: {old test source or ctest name: "why it may break (#issue)"}}
EXPECTED_BREAKS = {
    "v1.3.0": {
        "metl_umbrella_complete": "it requires the umbrella to include every header under metl/, but "
                                  "SCOPE.md section 3 already kept metl/exp/ (Tier 2) out of the umbrella "
                                  "in v1.3.0; the first exp header lands with #335",
    },
    "v1.5.0": {
        "tests/bits/parse_test.cpp": "it calls metl::detail::fold_hex, which is not public (README "
                                     "Status: metl::detail is not covered), and #461 dropped its "
                                     "limit_tail parameter",
    },
    "v1.11.0": {
        "metl_harden_floor_none_test": "it asserted that, at METL_HARDENING_NONE, a full "
                                       "static_unordered_map kept inserting until every bucket was "
                                       "taken: the bug #579 fixes. The insert past Capacity is now "
                                       "refused with METL_HARDEN",
        "metl_harden_floor_memory_test": "it asserted the same pre-#579 behaviour at "
                                         "METL_HARDENING_NONE for both unordered containers: inserts "
                                         "past Capacity going through until the buckets ran out",
    },
    # 2.0 removes what 1.15.0 deprecated (#645). These are the breaks the
    # deprecations announced, one entry per old file that used a removed name.
    "v1.15.0": {
        "tests/core/deprecated_names_test.cpp": "it calls the names 1.15.0 deprecated for removal in "
                                                "2.0; #662 removes them",
        "tests/memory/static_allocator_test.cpp": "static_allocator, deprecated in 1.15.0, is removed "
                                                  "by #662",
        "tests/conformance/conformance_alias_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_capacity_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_constinit_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_copy_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_move_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_removal_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_self_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_stability_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_std_parity_test.cpp": _REMOVED_TYPE,
        "tests/conformance/conformance_throwing_test.cpp": _REMOVED_TYPE,
        "tests/containers/constinit_size_test.cpp": _REMOVED_TYPE,
        "tests/containers/container_assert_trips_test.cpp": _REMOVED_TYPE,
        "tests/containers/copy_move_traits_test.cpp": _REMOVED_TYPE,
        "tests/containers/moved_from_contract_test.cpp": _REMOVED_TYPE,
        "tests/containers/recoverable_unchanged_test.cpp": _REMOVED_TYPE,
        "tests/containers/reentrant_throw_test.cpp": _REMOVED_TYPE,
        "tests/containers/sequence_reentrancy_test.cpp": _REMOVED_TYPE,
        "tests/containers/throwing_element_test.cpp": _REMOVED_TYPE,
        "tests/core/harden_floor_memory_test.cpp": _REMOVED_TYPE,
        "tests/core/hostile_types_test.cpp": _REMOVED_TYPE,
        "tests/core/rare_paths_test.cpp": _REMOVED_TYPE,
        "tests/sync/static_message_queue_test.cpp": _REMOVED_TYPE,
        "fuzz/fuzz_vocab.cpp": _REMOVED_TYPE,
        "metl_variant_stack_frame": _REMOVED_TYPE,
        "tests/containers/removal_reentrancy_test.cpp": _REMOVED_TYPE,
        "tests/control/control_contracts_test.cpp": _REMOVED_TYPE,
        "tests/core/ram_footprint_test.cpp": _REMOVED_TYPE,
        "tests/embedded/variant_stack_probe.cpp": _REMOVED_TYPE,
        "tests/vocab/emplace_self_alias_test.cpp": _REMOVED_TYPE,
        "tests/vocab/variant_regression_test.cpp": _REMOVED_TYPE,
        "tests/vocab/variant_selfassign_test.cpp": _REMOVED_TYPE,
        "tests/vocab/variant_state_pairs_test.cpp": _REMOVED_TYPE,
        "tests/vocab/variant_test.cpp": _REMOVED_TYPE,
        "tests/vocab/vocab_assert_trips_test.cpp": _REMOVED_TYPE,
        "tests/vocab/vocab_assignment_test.cpp": _REMOVED_TYPE,
        "tests/vocab/vocab_constant_init_test.cpp": _REMOVED_TYPE,
        "tests/exp/bitset_alias_test.cpp": "metl/exp/bitset.hpp, deprecated in 1.15.0, is removed by #662 (#527)",
        "tests/exp/intrusive_lists_alias_test.cpp": "the metl/exp/ intrusive list headers, deprecated in 1.15.0, "
                                                    "are removed by #662 (#520)",
        "tests/exp/once_flag_alias_test.cpp": "metl/exp/once_flag.hpp, deprecated in 1.15.0, is removed by #662 "
                                              "(#524)",
        "tests/core/compiler_test.cpp": "it tests the compiler.hpp variables and macros 1.15.0 deprecated, "
                                        "removed by #662 (#168)",
        "tests/sync/wait_test.cpp": "it uses METL_PREFETCH, deprecated in 1.15.0 and removed by #662 (#168)",
        "tests/control/intrusive_scheduler_test.cpp": "its helper header names coro::task_slot, the "
                                                      "scheduler's internal record, which #168 moves to detail",
        "metl_handle_pool_test": "it expected the slot just freed back from try_emplace; #642 reuses "
                                 "the slot freed longest ago, a reuse order 1.x never documented",
        "metl_example_handles_and_pools": "it showed a freed slot reused at once in a two-slot pool; "
                                          "#642's oldest-first reuse hands out the unused slot first",
        "tests/core/smoke_test.cpp": _VERSION_HEADER,
        "tests/core/version_test.cpp": _VERSION_HEADER,
    },
    "v2.0.0-alpha.1": {
        "tests/vocab/expected_trivial_destructor_test.cpp": "it asserted that expected<int, int> and "
                                                            "expected<void, int> are not trivially "
                                                            "copyable; #163 makes them trivially copyable "
                                                            "in 2.0.0-alpha.2, as planned for 2.0",
        "tests/core/conditional_noexcept_test.cpp": "it asserted that a Hash or KeyEqual whose move "
                                                    "can throw makes the unordered containers' move "
                                                    "throwing, and that the move runs it; #691 copies "
                                                    "the functors on move instead, so the copy decides "
                                                    "noexcept, as #317 decided for 2.0",
    },
    "v2.0.0-alpha.2": {
        "examples/callbacks.cpp": _SUBSCRIBE_ID,
        "examples/containers.cpp": _FIND_AND_INSERT,
        "fuzz/fuzz_flat_map.cpp": _FIND_ITERATOR,
        "fuzz/fuzz_flat_set.cpp": _FIND_AND_INSERT,
        "fuzz/fuzz_static_unordered_map.cpp": _FIND_ITERATOR,
        "fuzz/fuzz_unordered_set.cpp": _FIND_AND_INSERT,
        "tests/bits/bitfield_test.cpp": _BITFIELD_CONSTANT,
        "tests/bits/hash_by_value_test.cpp": _FIND_ITERATOR + "; and " + _C_STRING,
        "tests/conformance/conformance_alias_test.cpp": _FIND_ITERATOR,
        "tests/conformance/conformance_capacity_test.cpp": _INSERT_PAIR,
        "tests/conformance/conformance_copy_test.cpp": _INSERT_PAIR,
        "tests/conformance/conformance_move_test.cpp": _INSERT_PAIR,
        "tests/conformance/conformance_removal_test.cpp": _INSERT_PAIR,
        "tests/conformance/conformance_self_test.cpp": _INSERT_PAIR,
        "tests/conformance/conformance_stability_test.cpp": _INSERT_PAIR,
        "tests/conformance/conformance_std_parity_test.cpp": _INSERT_PAIR,
        "tests/conformance/conformance_throwing_test.cpp": _INSERT_PAIR,
        "tests/containers/alias_insert_test.cpp": _INSERT_PAIR,
        "tests/containers/associative_conversion_test.cpp": _FIND_AND_INSERT,
        "tests/containers/associative_erase_iterator_test.cpp": _INSERT_PAIR,
        "tests/containers/container_assert_trips_test.cpp": "it forged a flat_map and a flat_set iterator one byte into an element by reinterpret_cast from a pointer; #162 makes the flat iterator a class, so that position cannot be formed, and the stride check it tripped is gone",
        "tests/containers/container_edges_test.cpp": _FIND_AND_INSERT,
        "tests/containers/container_swap_test.cpp": _FIND_AND_INSERT,
        "tests/containers/contract_edges_test.cpp": _FIND_AND_INSERT,
        "tests/containers/flat_map_test.cpp": _FIND_AND_INSERT,
        "tests/containers/flat_set_test.cpp": _FIND_AND_INSERT,
        "tests/containers/functor_ebo_test.cpp": _INSERT_PAIR,
        "tests/containers/lookup_table_test.cpp": _FIND_ITERATOR,
        "tests/containers/moved_from_contract_test.cpp": _INSERT_PAIR,
        "tests/containers/operation_count_test.cpp": _INSERT_PAIR,
        "tests/containers/recoverable_api_test.cpp": _FIND_AND_INSERT + "; and " + _TRY_INSERT_BOOL,
        "tests/containers/recoverable_unchanged_test.cpp": _INSERT_PAIR,
        "tests/containers/static_unordered_map_emplace_test.cpp": _FIND_AND_INSERT,
        "tests/containers/static_unordered_map_test.cpp": _FIND_AND_INSERT,
        "tests/containers/static_unordered_set_test.cpp": _FIND_AND_INSERT,
        "tests/containers/throwing_element_test.cpp": _FIND_AND_INSERT,
        "tests/containers/unordered_erase_iteration_test.cpp": _FIND_AND_INSERT,
        "tests/containers/unordered_reclaim_test.cpp": _FIND_AND_INSERT,
        "tests/containers/unordered_wide_key_test.cpp": _FIND_AND_INSERT,
        "tests/containers/zero_capacity_test.cpp": (_LISTENER_ID + "; and " + _SUBSCRIBE_ID + "; and "
                                                    + _MONOTONIC_NOCOPY),
        "tests/containers/zero_length_test.cpp": _FIND_ITERATOR,
        "tests/control/control_contracts_test.cpp": _TYPED_DETACH + "; and " + _SUBSCRIBE_ID,
        "tests/control/coro_scheduler_reentrancy_test.cpp": _TYPED_DETACH,
        "tests/control/coro_scheduler_test.cpp": _TYPED_DETACH,
        "tests/control/event_dispatcher_reentrancy_test.cpp": _LISTENER_ID + "; and " + _SUBSCRIBE_ID,
        "tests/control/event_dispatcher_test.cpp": _LISTENER_ID + "; and " + _SUBSCRIBE_ID,
        "tests/control/r1_forms_test.cpp": _TYPED_DETACH,
        "tests/core/harden_floor_memory_test.cpp": _FIND_AND_INSERT,
        "tests/core/hostile_types_test.cpp": _FIND_ITERATOR,
        "tests/vocab/callable_as_functor_test.cpp": _INSERT_PAIR,
        "tests/vocab/expected_test.cpp": "it calls unexpected::value(), a non-std alias of error() that #561 removes",
        "tests/vocab/fixed_function_null_test.cpp": _TRY_ASSIGN,
        "tests/vocab/fixed_function_test.cpp": _TRY_ASSIGN,
        "tests/vocab/optional_triviality_test.cpp": "it asserts optional<const int> is copy-assignable and assigns one; #561 makes optional assignable only when T is, as std::optional",
        "tests/vocab/type_traits_test.cpp": "it tests metl::enable_if_t, is_same_v and the other std aliases, which #561 removes from type_traits.hpp",
        "tests/vocab/vocab_assert_trips_test.cpp": _OVERSIZED_CALLABLE,
        "tests/vocab/vocab_assignment_test.cpp": "it assigns optional<const int> and optional<const point>; #561 makes optional assignable only when T is, as std::optional",
    },
    "v2.0.0-alpha.3": {
        "metl_throwing_element_test": "it asserted that a flat_set or static_unordered_set whose move "
                                      "threw part-way kept every element in the source, whose state is "
                                      "documented as unspecified; those elements broke the set's order, "
                                      "so #802 empties the source; and that a hasher that throws while an "
                                      "insert rebuilds the unordered table empties it: #699 removed the rebuild",
        "metl_contract_edges_test": _CHAINED + ", emptied by a hasher that throws",
        "tests/conformance/conformance_alias_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_capacity_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_constinit_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_copy_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_move_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_removal_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_self_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_stability_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_std_parity_test.cpp": _HOME_BUCKET,
        "tests/conformance/conformance_throwing_test.cpp": _HOME_BUCKET,
        "tests/containers/associative_insert_result_test.cpp": _CHAINED,
        "tests/containers/functor_ebo_test.cpp": _CHAINED + ", by naming the members a table has",
        "tests/containers/static_unordered_map_test.cpp": _CHAINED + ", by its bucket_count",
        "tests/containers/static_unordered_set_test.cpp": _CHAINED + ", by its bucket_count",
        "tests/containers/unordered_reclaim_test.cpp": _CHAINED + ", by its bucket_count",
        "tests/core/ram_footprint_test.cpp": _CHAINED + ", by its bucket_count and size",
    },
    "v2.0.0-alpha.5": {
        "tests/containers/zero_capacity_test.cpp": "it pins sizeof(flat_map<int, int, 0>) to two words, one of "
                                                   "them padding; #271 drops the padding, and no document "
                                                   "promised that size",
    },
}

# Where a tree states its own version: (file, pattern whose group 2 is the version).
VERSION_STAMPS = [
    ("CMakeLists.txt", re.compile(r"(\n  VERSION )([0-9]+\.[0-9]+\.[0-9]+)(\n)")),
    ("components/metl/idf_component.yml", re.compile(r"(\nversion: \")([0-9.]+)(\"\n)")),
]

# The target a failed build step names. make: GNU make 4 puts the makefile and
# line before it, make 3.81 (macOS) does not. Ninja: newer releases add the
# exit code. PARSE_CASES has one line of each.
FAILED_MAKE = re.compile(r"\*\*\* \[(?:[^\]]*?:\d+: )?([^\]]+)\] Error")
FAILED_NINJA = re.compile(r"^FAILED: (?:\[code=\d+\] )?(.+?)\s*$", re.MULTILINE)
# An object, at the top level or in a subdirectory: <dir/>CMakeFiles/<t>.dir/<source>.o,
# where <source> is relative to <dir>.
OBJECT = re.compile(r"^((?:.*/)?)CMakeFiles/[^/]+\.dir/(.+?)\.(?:o|obj)$")
# ctest, after "The following tests FAILED:":
#   	 12 - metl_x_test (Failed)
FAILED_TEST = re.compile(r"^\s*\d+ - (\S+) \((Failed|SEGFAULT|Subprocess aborted|Timeout|Exception|"
                         r"Child aborted|ILLEGAL|BUS error|OTHER_FAULT)\)", re.MULTILINE)


def build_failures(output):
    """The old sources and link targets a build's output says failed."""
    broken = set()
    for target in FAILED_MAKE.findall(output) + [name for line in FAILED_NINJA.findall(output)
                                                 for name in line.split()]:
        obj = OBJECT.match(target)
        if obj:
            broken.add(obj.group(1) + obj.group(2))
        elif "CMakeFiles/" not in target and pathlib.PurePosixPath(target).name != "all":
            broken.add(pathlib.PurePosixPath(target).name)  # a link step: the target's name
    return broken


def keep_going(generator):
    """The native build tool's keep-going flag for a CMake generator."""
    if "Ninja" in generator:
        return ["-k", "0"]  # `ninja -k` takes a count; 0 means no limit
    if "Makefiles" in generator:
        return ["-k"]
    return []


# (build output, what it must name), in the forms make 3.81, make 4 and Ninja
# print, for targets at the top level and in a subdirectory.
PARSE_CASES = [
    ("make[2]: *** [CMakeFiles/metl_x_test.dir/build.make:79: CMakeFiles/metl_x_test.dir/tests/x_test.cpp.o] Error 1",
     {"tests/x_test.cpp"}),
    ("make[2]: *** [CMakeFiles/metl_x_test.dir/tests/x_test.cpp.o] Error 1", {"tests/x_test.cpp"}),
    ("make[2]: *** [CMakeFiles/metl_x_test.dir/build.make:120: metl_x_test] Error 1", {"metl_x_test"}),
    ("make[2]: *** [tests/CMakeFiles/metl_x_test.dir/build.make:76: "
     "tests/CMakeFiles/metl_x_test.dir/containers/x_test.cpp.o] Error 1", {"tests/containers/x_test.cpp"}),
    ("make[2]: *** [tests/CMakeFiles/metl_x_test.dir/build.make:120: tests/metl_x_test] Error 1", {"metl_x_test"}),
    ("make[1]: *** [CMakeFiles/Makefile2:1234: tests/CMakeFiles/metl_x_test.dir/all] Error 2\n"
     "make: *** [Makefile:146: all] Error 2", set()),
    ("FAILED: CMakeFiles/metl_x_test.dir/tests/x_test.cpp.o \n/usr/bin/c++ -c x", {"tests/x_test.cpp"}),
    ("FAILED: [code=1] tests/CMakeFiles/metl_x_test.dir/containers/x_test.cpp.o", {"tests/containers/x_test.cpp"}),
    ("FAILED: [code=1] tests/metl_x_test \n: && /usr/bin/c++ ...", {"metl_x_test"}),
]


def git(*args, cwd=REPO):
    return subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True, check=True).stdout.strip()


def previous_release(cwd=REPO):
    # Not a tag on HEAD itself: release.yml runs ci.yml on the tagged commit,
    # and that release is not the one whose tests these headers must still pass.
    on_head = git("tag", "--points-at", "HEAD", cwd=cwd).split()
    return git("describe", "--tags", "--abbrev=0", "--match", "v[0-9]*.[0-9]*.[0-9]*",
               *(f"--exclude={tag}" for tag in on_head), "HEAD", cwd=cwd)


def previous_release_failures():
    """previous_release() in a scratch history: v1.0.0, then v1.1.0, then an untagged commit."""
    failures = []
    with tempfile.TemporaryDirectory() as scratch:
        env = ("-c", "user.name=t", "-c", "user.email=t@t", "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false")
        git("init", "-q", cwd=scratch)
        for tag, want in (("v1.0.0", None), ("v1.1.0", "v1.0.0"), (None, "v1.1.0")):
            git(*env, "commit", "-q", "--allow-empty", "-m", tag or "next", cwd=scratch)
            if tag:
                git(*env, "tag", "-a", "-m", tag, tag, cwd=scratch)
            if want is None:
                continue
            got = previous_release(cwd=scratch)
            if got != want:
                # The release run of ci.yml is on the tagged commit itself: compared with
                # itself, the check would pass whatever the headers did to the last release.
                failures.append(f"previous_release() on {tag or 'an untagged commit'} = {got}, want {want}")
    return failures


def stage(tag, root):
    """The tag's tree under `root`, with the working tree's include/ in place of its own."""
    archive = root / "tag.tar"
    subprocess.run(["git", "archive", "--format=tar", "-o", str(archive), tag], cwd=REPO, check=True)
    tree = root / "tree"
    tree.mkdir()
    with tarfile.open(archive) as tar:
        tar.extractall(tree, filter="data")
    archive.unlink()
    # `git archive` honours export-ignore, which would drop old tests without a
    # word; every file the tag holds must be here.
    missing = [name for name in git("ls-tree", "-r", "--name-only", tag).splitlines()
               if not (tree / name).exists() and not (tree / name).is_symlink()]
    if missing:
        raise SystemExit(f"::error::git archive {tag} left out {len(missing)} file(s), "
                         f"such as {missing[0]}; export-ignore in .gitattributes?")
    shutil.rmtree(tree / "include")
    shutil.copytree(REPO / "include", tree / "include")
    restamp(tree)
    return tree


def restamp(tree):
    """Give the staged tree the version of the headers it now holds (#403).

    tests/core/version_test.cpp checks that metl::version_* matches the
    CMakeLists project(VERSION), and the CMakeLists checks the ESP-IDF manifest
    against it. Left at the tag's version, the old test fails on every release
    PR, though the version stamps are no API promise.
    """
    for name, stamp in VERSION_STAMPS:
        current = stamp.search((REPO / name).read_text(encoding="utf-8"))
        path = tree / name
        text = path.read_text(encoding="utf-8")
        if current is None or not stamp.search(text):
            raise SystemExit(f"::error::no version stamp in {name}; update VERSION_STAMPS in "
                             f"{pathlib.Path(__file__).name}")
        path.write_text(stamp.sub(lambda match: match.group(1) + current.group(2) + match.group(3), text, count=1),
                        encoding="utf-8")


def build_and_test(tree, build, targets=None, compiler=None):
    """Returns (configure output or None, sorted list of what broke)."""
    configure = ["cmake", "-B", str(build), "-S", str(tree), "-DCMAKE_BUILD_TYPE=Debug", "-DMETL_INSTALL=OFF",
                 "-DMETL_BUILD_EXAMPLES=ON"]
    if compiler:
        configure.append(f"-DCMAKE_CXX_COMPILER={compiler}")
    # A deprecation keeps old code building: that is what it is for (#645). The
    # old tree's examples build with -Werror, so without this every deprecated
    # name an old example uses would read as a break, and nothing could ever be
    # deprecated. The warning is still printed; only its promotion is dropped.
    configure.append(f"-DCMAKE_CXX_FLAGS={DEPRECATION_STAYS_A_WARNING}")
    result = subprocess.run(configure, capture_output=True, text=True)
    if result.returncode != 0:
        return result.stdout + result.stderr, []
    command = ["cmake", "--build", str(build), "-j", str(os.cpu_count() or 2)]
    for target in targets or []:
        command += ["--target", target]
    # Keep going past the first failure, so one run names every old file that
    # broke. The flag is the native tool's: `-- -k` alone stops Ninja at once.
    cache = (pathlib.Path(build) / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    generator = re.search(r"^CMAKE_GENERATOR:INTERNAL=(.*)$", cache, re.MULTILINE)
    flags = keep_going(generator.group(1) if generator else "")
    if flags:
        command += ["--", *flags]
    result = subprocess.run(command, capture_output=True, text=True)
    output = result.stdout + result.stderr
    broken = build_failures(output)
    if targets is None:
        tests = subprocess.run(["ctest", "--output-on-failure", "--no-tests=error", "-j", "4",
                                "--timeout", "300"],
                               cwd=build, capture_output=True, text=True)
        broken |= {name for name, _ in FAILED_TEST.findall(tests.stdout)}
        if tests.returncode != 0 and not broken:
            return tests.stdout[-2000:], []
    elif result.returncode != 0 and not broken:
        return output[-2000:], []
    return None, sorted(broken)


def check(tag, compiler=None, keep=None):
    expected = EXPECTED_BREAKS.get(tag, {})
    root = pathlib.Path(keep) if keep else pathlib.Path(tempfile.mkdtemp(prefix="metl-compat-"))
    try:
        if keep and root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True, exist_ok=True)
        tree = stage(tag, root)
        print(f"building {tag}'s tests and examples against the current include/")
        error, broken = build_and_test(tree, root / "build", compiler=compiler)
    finally:
        if not keep:
            shutil.rmtree(root, ignore_errors=True)
    if error is not None:
        print(f"::error::could not build or run {tag}'s tree at all:\n{error}", file=sys.stderr)
        return 1
    failures = 0
    for name in broken:
        if name in expected:
            print(f"  expected  {name}: {expected[name]}")
            continue
        print(f"::error::{name} from {tag} no longer builds or passes against the current headers. "
              f"Either the change breaks source compatibility (undo it, or it waits for a major "
              f"version) or the old test relied on something never promised (record it in "
              f"EXPECTED_BREAKS with the issue).", file=sys.stderr)
        failures += 1
    for name in sorted(set(expected) - set(broken)):
        print(f"::error::EXPECTED_BREAKS[{tag!r}] names {name}, which builds and passes: remove the entry.",
              file=sys.stderr)
        failures += 1
    if failures:
        return 1
    print(f"source compatible with {tag}: every old test and example builds and passes"
          + (f" ({len(expected)} recorded exception(s))" if expected else ""))
    return 0


def self_test(tag, compiler=None):
    """A deliberate signature change must fail, naming the old test it broke."""
    # The parsing first: it needs no build, and a form it misses would leave
    # the build below reporting "could not build" instead of the file's name.
    for output, names in PARSE_CASES:
        if build_failures(output) != names:
            print(f"::error::self-test: build_failures({output!r}) = {build_failures(output)}, want {names}",
                  file=sys.stderr)
            return 1
    for failure in previous_release_failures():
        print(f"::error::self-test: {failure}", file=sys.stderr)
        return 1
    for generator, flags in (("Unix Makefiles", ["-k"]), ("Ninja", ["-k", "0"]),
                             ("Ninja Multi-Config", ["-k", "0"]), ("Xcode", [])):
        if keep_going(generator) != flags:
            print(f"::error::self-test: keep_going({generator!r}) = {keep_going(generator)}, want {flags}",
                  file=sys.stderr)
            return 1
    root = pathlib.Path(tempfile.mkdtemp(prefix="metl-compat-self-test-"))
    try:
        tree = stage(tag, root)
        for name, stamp in VERSION_STAMPS:
            staged = stamp.search((tree / name).read_text(encoding="utf-8")).group(2)
            current = stamp.search((REPO / name).read_text(encoding="utf-8")).group(2)
            if staged != current:
                print(f"::error::self-test: the staged {name} says {staged}, but the headers it builds "
                      f"are {current}", file=sys.stderr)
                return 1
        header = tree / "include" / "metl" / "fixed_vector.hpp"
        text = header.read_text()
        if "bool try_push_back(" not in text:
            print("::error::self-test anchor `bool try_push_back(` is gone from fixed_vector.hpp; "
                  "pick another signature to change", file=sys.stderr)
            return 1
        header.write_text(text.replace("bool try_push_back(", "bool try_push_back_renamed("))
        error, broken = build_and_test(tree, root / "build", targets=["metl_fixed_vector_test"],
                                       compiler=compiler)
    finally:
        shutil.rmtree(root, ignore_errors=True)
    want = "tests/containers/fixed_vector_test.cpp"
    if error is not None or want not in broken:
        print(f"::error::self-test: renaming fixed_vector::try_push_back should break {want} "
              f"and name it; got {broken or error}", file=sys.stderr)
        return 1
    print(f"self-test passed: a renamed member breaks {tag}'s {want}, and the report names it")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--tag", help="release to check against (default: the newest one reachable from HEAD, not on it)")
    parser.add_argument("--compiler", help="CMAKE_CXX_COMPILER for the build")
    parser.add_argument("--keep", help="build here and keep it, instead of a temporary directory")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    try:
        tag = args.tag or previous_release()
    except subprocess.CalledProcessError:
        print("::error::no vX.Y.Z tag is reachable from HEAD. A shallow checkout has no tags: "
              "fetch with `fetch-depth: 0`.", file=sys.stderr)
        return 1
    if args.self_test:
        return self_test(tag, args.compiler)
    return check(tag, args.compiler, args.keep)


if __name__ == "__main__":
    sys.exit(main())
