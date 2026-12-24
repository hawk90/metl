cmake_minimum_required(VERSION 3.16)

project(
  metl
  VERSION 2.0.0
  DESCRIPTION "Modern Embedded Template Library"
  HOMEPAGE_URL "https://github.com/hawk90/metl"
  LANGUAGES CXX
)

# The version is written in three places a release must agree on: here, the
# METL_VERSION_* macros in include/metl/detail/abi.hpp (checked by
# tests/core/version_test.cpp) and the ESP-IDF component manifest (checked
# here, at configure time, so every CI job catches a mismatch -- not only the
# release job, after the tag is already pushed).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/components/metl/idf_component.yml" _metl_idf_version
     REGEX "^version: \"[0-9.]+\"$")
if(NOT _metl_idf_version STREQUAL "version: \"${PROJECT_VERSION}\"")
  message(FATAL_ERROR "components/metl/idf_component.yml has '${_metl_idf_version}', "
                      "but project(VERSION) is ${PROJECT_VERSION}. Move them together.")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(MetlCcRules)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
# Tests and docs default ON only when METL is the top-level project. Under
# add_subdirectory or FetchContent they would add METL's tests to the
# consumer's build and ctest, and require Threads, which a bare-metal toolchain
# may not provide. (PROJECT_IS_TOP_LEVEL needs CMake 3.21; the floor is 3.16.)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_metl_is_top_level ON)
else()
  set(_metl_is_top_level OFF)
endif()

option(METL_BUILD_TESTS "Build METL tests (default: ON only as the top-level project)"
       ${_metl_is_top_level})
option(METL_BUILD_EXAMPLES "Build METL examples" OFF)
option(METL_BUILD_EMBEDDED_SMOKE
       "Build the freestanding embedded smoke compile-check static library" OFF)
option(METL_ENABLE_ASAN "Enable AddressSanitizer for tests" OFF)
option(METL_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer for tests" OFF)
option(METL_ENABLE_TSAN "Enable ThreadSanitizer for tests" OFF)
option(METL_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(METL_INSTALL "Generate install targets" ON)
# One level for every target that links metl::metl (README, "Hardening level").
# Empty: nothing is exported, and each target may define METL_HARDENING itself.
# Not set() when the consumer already set a plain variable: under this minimum
# version's policies, set(... CACHE) would discard it without a word.
if(NOT DEFINED METL_HARDENING_LEVEL)
  set(METL_HARDENING_LEVEL "" CACHE STRING
      "METL_HARDENING for every target that links METL: 0 (NONE), 1 (FAST), 2 (DEBUG); empty leaves it to each target")
  set_property(CACHE METL_HARDENING_LEVEL PROPERTY STRINGS "" 0 1 2)
endif()
if(NOT METL_HARDENING_LEVEL MATCHES "^[012]?$")
  message(FATAL_ERROR "METL_HARDENING_LEVEL is '${METL_HARDENING_LEVEL}'. Use 0 (NONE), 1 (FAST) or 2 (DEBUG), "
                      "or leave it empty.")
endif()
option(METL_BUILD_FUZZERS
       "Build the libFuzzer harnesses (Clang only; links -fsanitize=fuzzer,address,undefined)" OFF)
option(METL_BUILD_BENCHMARKS "Build the micro-benchmarks (host only; always compiled -O2)" OFF)
option(METL_ENABLE_COVERAGE "Instrument the tests for source-based coverage (Clang/GCC)" OFF)
option(METL_ENABLE_COVERAGE_MCDC "With METL_ENABLE_COVERAGE on Clang 18+, also record MC/DC" OFF)

# ---------------------------------------------------------------------------
# Public library  (umbrella header-only target)
# ---------------------------------------------------------------------------
# GLOBbed, not listed: a hand-kept copy of the tree had drifted nine headers
# behind it. The list only feeds IDEs (INTERFACE_SOURCES); consumers get the
# include directory either way.
file(GLOB_RECURSE _metl_headers CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/include/metl/*.hpp)

metl_cc_library(
  NAME metl
  HDRS ${_metl_headers}
  INCLUDES
    # The installed directory comes from install(TARGETS ... INCLUDES DESTINATION),
    # which follows CMAKE_INSTALL_INCLUDEDIR (#791).
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
# A name of its own, not METL_HARDENING: CMake would pass both values to a target
# that also defines METL_HARDENING, and the last on the command line would win.
# The header compares the two instead (include/metl/detail/abi.hpp).
if(NOT METL_HARDENING_LEVEL STREQUAL "")
  target_compile_definitions(metl INTERFACE METL_PROJECT_HARDENING=${METL_HARDENING_LEVEL})
endif()

# ---------------------------------------------------------------------------
# Test options  (warnings + sanitizers — only linked by tests)
# ---------------------------------------------------------------------------
if(METL_BUILD_TESTS)
  enable_testing()

  find_package(Threads REQUIRED)

  metl_cc_library(
    NAME metl_test_options
    DEPS metl::metl
  )

  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(metl_test_options INTERFACE
      -Wall -Wextra -Wpedantic
      -Wshadow -Wnon-virtual-dtor -Wcast-align
      -Wnull-dereference -Wdouble-promotion -Wformat=2)
    if(METL_WARNINGS_AS_ERRORS)
      target_compile_options(metl_test_options INTERFACE -Werror)
    endif()
    if(METL_ENABLE_ASAN)
      target_compile_options(metl_test_options INTERFACE -fsanitize=address -fno-omit-frame-pointer)
      target_link_options(metl_test_options INTERFACE -fsanitize=address)
      # Tells fixed_vector_asan_test that skipping is a failure in this build.
      target_compile_definitions(metl_test_options INTERFACE METL_TEST_ASAN_BUILD=1)
    endif()
    if(METL_ENABLE_UBSAN)
      target_compile_options(metl_test_options INTERFACE -fsanitize=undefined -fno-omit-frame-pointer)
      target_link_options(metl_test_options INTERFACE -fsanitize=undefined)
    endif()
    if(METL_ENABLE_TSAN)
      target_compile_options(metl_test_options INTERFACE -fsanitize=thread -fno-omit-frame-pointer)
      target_link_options(metl_test_options INTERFACE -fsanitize=thread)
    endif()
    # Coverage instrumentation. Source-based (llvm-cov) on Clang, gcov on GCC.
    #
    # -O0 -g on purpose: an optimized build merges and reorders branches, so the
    # report describes code the compiler produced rather than code that was
    # written, and a branch that was inlined away reads as covered.
    #
    # Each test binary writes its profile under its own name: tools/coverage.py
    # reads every binary with only its own profile, because the test programs
    # share function names that a merged profile cannot tell apart.
    if(METL_ENABLE_COVERAGE)
      if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|AppleClang")
        target_compile_options(metl_test_options INTERFACE
          -fprofile-instr-generate=${CMAKE_BINARY_DIR}/profraw/$<TARGET_PROPERTY:NAME>-%p.profraw
          -fcoverage-mapping -O0 -g)
        target_link_options(metl_test_options INTERFACE -fprofile-instr-generate)
        if(METL_ENABLE_COVERAGE_MCDC)
          target_compile_options(metl_test_options INTERFACE -fcoverage-mcdc)
        endif()
      else()
        target_compile_options(metl_test_options INTERFACE --coverage -O0 -g)
        target_link_options(metl_test_options INTERFACE --coverage)
      endif()
    endif()
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    target_compile_options(metl_test_options INTERFACE /W4 /permissive-)
    if(METL_WARNINGS_AS_ERRORS)
      target_compile_options(metl_test_options INTERFACE /WX)
    endif()
  endif()

  # -------------------------------------------------------------------------
  # Test suite  (Bazel-style — one rule per test, srcs listed explicitly)
  # -------------------------------------------------------------------------
  # Tests are grouped into subdirectories purely for navigation; each entry is
  # `<subdir>/<name>` mapping to tests/<subdir>/<name>_test.cpp with target
  # metl_<name>_test. Kept an explicit list (not a glob) to match the Bazel-style
  # rules — srcs are enumerated, reviewable, and reproducible. The shared
  # tests/metl_check.hpp helper is put on every test's include path via INCLUDES.
  # (The threaded tests need Threads::Threads and are wired separately below.)
  set(_metl_tests
    # containers/
    containers/fixed_vector containers/fixed_vector_asan containers/fixed_string containers/fixed_string_literal containers/removal_reentrancy
    containers/reentrant_throw
    containers/fixed_deque containers/fixed_queue containers/fixed_stack
    containers/ring_buffer containers/flat_map containers/flat_set
    containers/static_unordered_map containers/static_unordered_set containers/associative_conversion
    containers/unordered_wide_key
    containers/unordered_churn containers/chained_index
    containers/static_unordered_map_emplace containers/lookup_table
    containers/recoverable_api containers/fixed_priority_queue containers/sequence_queries
    containers/operation_count containers/alias_insert containers/unordered_erase_iteration
    containers/throwing_element containers/invariant_sweep containers/sequence_sweep containers/array_storage containers/self_range containers/sequence_reentrancy containers/constructor_reentry
    containers/recoverable_unchanged
    containers/contract_edges containers/associative_erase_iterator containers/container_edges
    containers/associative_find containers/associative_erase_key
    containers/associative_insert_result
    containers/associative_read_only_key
    containers/associative_read_only_map
    containers/container_assert_trips containers/container_swap containers/moved_from_contract
    containers/intrusive_forward_list containers/intrusive_list containers/copy_move_traits
    containers/constinit_size containers/zero_length containers/zero_capacity containers/functor_ebo
    # conformance/  (one property, every registered type -- #320)
    conformance/conformance_removal conformance/conformance_capacity conformance/conformance_move
    conformance/conformance_self conformance/conformance_copy conformance/conformance_throwing
    conformance/conformance_stability conformance/conformance_alias conformance/conformance_constinit
    conformance/conformance_std_parity
    # memory/
    memory/arena_allocator memory/monotonic_buffer
    memory/object_pool memory/allocator_overflow
    memory/arena_throwing_ctor memory/object_pool_foreign_ptr
    memory/handle_pool memory/handle_pool_constant_init memory/pool_reentrancy
    memory/pool_sweep
    memory/pool_trivial_destructor
    # sync/
    sync/spsc_queue sync/atomic_ref sync/atomic_ref_rmw sync/atomic_handle sync/wait
    sync/spsc_queue_cached_index sync/lock sync/mpmc_queue sync/mpmc_queue_retry sync/queue_copy_sweep sync/irq_masking sync/irq_lock_unprivileged
    sync/spsc_byte_ring sync/spsc_byte_ring_overcommit sync/audit_regressions sync/guarded_regressions
    sync/tick_extender sync/tick_extender_irq sync/index_distance sync/once_flag sync/once_flag_irq
    # vocab/
    vocab/optional vocab/optional_constexpr vocab/expected vocab/expected_regression vocab/in_place
    vocab/expected_trivial_destructor vocab/optional_triviality vocab/expected_triviality
    vocab/span vocab/function_ref
    vocab/fixed_function vocab/fixed_function_const vocab/fixed_function_null vocab/callable_reentrancy vocab/delegate
    vocab/callable_as_functor
    vocab/callable_reference_return vocab/vocab_std_parity vocab/vocab_constant_init
    vocab/intrusive_ptr vocab/intrusive_ptr_atomic vocab/intrusive_ptr_contract vocab/intrusive_ptr_alias vocab/scope_exit vocab/type_traits
    vocab/emplace_self_alias vocab/vocab_assignment vocab/versioned_handle vocab/expected_reentrancy
    vocab/vocab_assert_trips vocab/expected_assert_trips vocab/engaged_sweep vocab/callable_sweep
    vocab/optional_state_pairs vocab/expected_state_pairs
    vocab/fixed_function_state_pairs vocab/intrusive_ptr_state_pairs
    # bits/
    bits/bit bits/bitfield bits/crc8 bits/crc16 bits/crc32 bits/hash
    bits/hash_unique_repr bits/hash_by_value bits/endian bits/mmio bits/mmio_regression bits/register_access
    bits/crc_table_equivalence bits/format bits/parse bits/bitset
    # control/
    control/r1_forms control/fsm control/fsm_reentrancy control/event_dispatcher control/event_dispatcher_reentrancy control/event_dispatcher_sweep
    control/coro_protothread control/coro_protothread_nested_switch control/coro_scheduler control/coro_scheduler_reentrancy
    control/coro_stepper control/coro_deadline_scheduler control/control_contracts
    control/intrusive_scheduler control/immovable
    # core/  (assert/compiler + the METL_HARDENING level checks + smoke)
    core/assert core/compiler core/smoke core/ram_footprint core/version core/over_aligned
    core/hardening_none core/hardening_fast core/hardening_debug core/hostile_types
    core/harden_floor_none core/harden_floor_memory core/low_findings core/audit_g6
    core/conditional_noexcept core/rare_paths core/utility_assert_trips core/assert_strings_off
  )

  foreach(_t IN LISTS _metl_tests)
    get_filename_component(_name "${_t}" NAME)  # strip subdir → e.g. fixed_vector
    metl_cc_test(
      NAME metl_${_name}_test
      SRCS tests/${_t}_test.cpp
      DEPS metl::metl_test_options
      INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
      LABELS "metl"
    )
    # A test that longjmps out of an assert handler leaves through noexcept
    # frames. On MSVC x64 longjmp unwinds like an exception, and under /EHsc
    # which destructors that unwind runs in a noexcept frame depends on the
    # optimizer -- a #215 change to inlined code hung one such test. Without
    # /EH, longjmp runs no destructors, as on every other compiler.
    if(MSVC)
      file(READ tests/${_t}_test.cpp _src)
      if(_src MATCHES "<csetjmp>|hardening_common\\.h|assert_trip\\.hpp")
        # C4611 warns that setjmp may skip destructors -- which, built
        # without /EH, is exactly and only what happens.
        target_compile_options(metl_${_name}_test PRIVATE /EHs-c- /wd4611)
        target_compile_definitions(metl_${_name}_test PRIVATE _HAS_EXCEPTIONS=0)
      endif()
    endif()
  endforeach()
  # tests/core/version_test.cpp compares metl::version with these.
  target_compile_definitions(metl_version_test PRIVATE
    METL_EXPECTED_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    METL_EXPECTED_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    METL_EXPECTED_VERSION_PATCH=${PROJECT_VERSION_PATCH})

  # -------------------------------------------------------------------------
  # Multi-threaded concurrency tests (need a threading runtime): spsc_queue,
  # atomic_handle, spsc_byte_ring, mpmc_queue (two), the queues' linearizability,
  # size_hint_observer and once_flag. Built and
  # run in every configuration, including the TSAN sanitizer job where they
  # actually validate those types' memory ordering.
  # -------------------------------------------------------------------------
  # Three translation units, linked in this order on purpose: the first pushes
  # into queues that the second defines, from a global constructor. Only a
  # constant-initialized queue keeps what was pushed (see the test).
  metl_cc_test(
    NAME metl_init_order_test
    SRCS tests/sync/init_order_early.cpp tests/sync/init_order_queues.cpp tests/sync/init_order_test.cpp
    DEPS metl::metl_test_options
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/sync
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_spsc_queue_threaded_test
    SRCS tests/sync/spsc_queue_threaded_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_atomic_handle_threaded_test
    SRCS tests/sync/atomic_handle_threaded_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_spsc_byte_ring_threaded_test
    SRCS tests/sync/spsc_byte_ring_threaded_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_mpmc_queue_threaded_test
    SRCS tests/sync/mpmc_queue_threaded_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_queue_linearizability_test
    SRCS tests/sync/queue_linearizability_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/sync
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_mpmc_queue_stall_threaded_test
    SRCS tests/sync/mpmc_queue_stall_threaded_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_size_hint_observer_threaded_test
    SRCS tests/sync/size_hint_observer_threaded_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "metl"
  )

  metl_cc_test(
    NAME metl_once_flag_threaded_test
    SRCS tests/sync/once_flag_threaded_test.cpp
    DEPS metl::metl_test_options Threads::Threads
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "metl"
  )

  # -------------------------------------------------------------------------
  # Fuzz-harness replay.
  #
  # The harnesses under fuzz/ hold the only reference models in the tree -- #82
  # put a std::map oracle behind flat_map and static_unordered_map, and the set
  # harnesses carry hand-rolled ones. Until now those oracles ran in exactly two
  # places: the `fuzz-smoke` job (Ubuntu, clang, libFuzzer) and ClusterFuzzLite.
  # They did not run on macOS, on gcc, on any cross target, or under QEMU,
  # because libFuzzer was needed to invoke them at all.
  #
  # Nothing about a harness needs libFuzzer: LLVMFuzzerTestOneInput takes bytes.
  # fuzz/replay_main.cpp supplies them from a fixed seed, which gives up the
  # coverage guidance and keeps the oracles. Not a replacement for fuzzing --
  # a PRNG does not reach what coverage-guided mutation reaches, and the
  # accumulated corpus is worth more than any seed.
  #
  # GLOBbed rather than listed. A second copy of the harness list is exactly
  # what check_docs.py rule D4 exists to prevent, and a harness silently missing
  # from this list would be a harness whose oracle silently stops running.
  # CONFIGURE_DEPENDS re-globs on build, so a new harness is picked up without
  # anyone remembering to.
  # -------------------------------------------------------------------------
  file(GLOB _metl_fuzz_harnesses CONFIGURE_DEPENDS
       "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/fuzz_*.cpp")
  if(NOT _metl_fuzz_harnesses)
    message(FATAL_ERROR
      "no fuzz/fuzz_*.cpp found -- a replay suite over nothing would pass silently")
  endif()
  foreach(_h IN LISTS _metl_fuzz_harnesses)
    get_filename_component(_hn "${_h}" NAME_WE)
    # -Wno-stringop-overflow, on GNU, on these targets only, and the reason is
    # not "it was noisy".
    #
    # Ubuntu's gcc reports `writing 16 bytes into a region of size 15` on
    # byte_reader::c_string with the note `at offset [50, 65] into destination
    # object 'buf' of size 65`. The buffer is 65 bytes and the highest index
    # written is 64: gcc vectorises the copy and widens its range for the
    # length past what the clamp allows. Two attempts to make the bound
    # provable -- restating it in the loop condition, then taking the array by
    # reference so the size is a compile-time constant -- did not move it.
    #
    # What settles it is not the third attempt but the evidence: this code is
    # ALREADY covered by AddressSanitizer and UndefinedBehaviorSanitizer at
    # runtime, in `fuzz-smoke` and in every ClusterFuzzLite run, over the
    # accumulated corpus. A runtime sanitizer over hostile input is strictly
    # stronger than a static heuristic that mis-ranges a loop, so switching the
    # heuristic off HERE costs no real detection.
    #
    # Scoped to the replay targets so the harnesses keep the warning everywhere
    # else, and expressed in the build rather than as a pragma in the header,
    # which would follow the code into the real fuzz builds too.
    metl_cc_test(
      NAME metl_replay_${_hn}
      SRCS ${_h} fuzz/replay_main.cpp
      DEPS metl::metl_test_options
      INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/fuzz
      DEFINES METL_REPLAY_ROUNDS=500
      COPTS $<$<CXX_COMPILER_ID:GNU>:-Wno-stringop-overflow>
      LABELS "metl;replay"
    )
  endforeach()

  # -------------------------------------------------------------------------
  # Header hygiene checks
  #   (a) self-containment: every public header compiles as its own TU
  #   (b) umbrella completeness: metl.hpp includes every other public header
  # Gated with the rest of the test surface (skipped e.g. on the freestanding
  # ARM cross build, whose curated freestanding check is embedded_smoke).
  # -------------------------------------------------------------------------
  option(METL_BUILD_HEADER_CHECKS
         "Build per-header self-containment + umbrella completeness checks" ON)
  if(METL_BUILD_HEADER_CHECKS)
    # (a) Generate one translation unit per public header, each including only
    # that header, and compile them. Building the target IS the check: a header
    # that is not self-contained fails to compile. CONFIGURE_DEPENDS re-globs so
    # newly added headers are picked up automatically.
    file(GLOB_RECURSE _metl_public_headers
         RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/include
         CONFIGURE_DEPENDS
         ${CMAKE_CURRENT_SOURCE_DIR}/include/metl/*.hpp)

    set(_selfcontain_srcs "")
    set(_selfcontain_dir ${CMAKE_CURRENT_BINARY_DIR}/header_checks)
    foreach(_h IN LISTS _metl_public_headers)
      string(MAKE_C_IDENTIFIER "${_h}" _id)
      set(_gen ${_selfcontain_dir}/selfcontain_${_id}.cpp)
      set(_content "#include <${_h}>\n")
      # Only (re)write when content changes, to avoid needless rebuilds.
      set(_existing "")
      if(EXISTS ${_gen})
        file(READ ${_gen} _existing)
      endif()
      if(NOT _existing STREQUAL _content)
        file(WRITE ${_gen} "${_content}")
      endif()
      list(APPEND _selfcontain_srcs ${_gen})
    endforeach()

    add_library(metl_header_self_contained OBJECT ${_selfcontain_srcs})
    target_link_libraries(metl_header_self_contained PRIVATE metl::metl)
    target_compile_features(metl_header_self_contained PRIVATE cxx_std_17)
    set_target_properties(metl_header_self_contained PROPERTIES METL_KIND header_check)

    # Register the self-containment build as a CTest test too, so `ctest` alone
    # (as CI runs it) fails if any header stops being self-contained.
    #
    # Every test that runs `cmake --build` on this tree holds the
    # metl_cmake_build lock: under `ctest -j` two concurrent builds of one tree
    # race on the generator's own files (MSBuild's ZERO_CHECK .tlog on MSVC).
    add_test(
      NAME metl_header_self_contained
      COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR}
              --target metl_header_self_contained --config $<CONFIG>)
    set_tests_properties(metl_header_self_contained PROPERTIES LABELS "metl" TIMEOUT 300 RESOURCE_LOCK metl_cmake_build)

    # (c) One-definition linkage. The TUs in (a) are compiled, never linked, so
    # a non-template function DEFINED in a header without `inline` -- a strong
    # symbol in every TU that includes it -- passed. Two TUs that each include
    # every public header, linked into one program, fail with a duplicate
    # symbol instead. Building the target is the check.
    set(_odr_includes "")
    foreach(_h IN LISTS _metl_public_headers)
      string(APPEND _odr_includes "#include <${_h}>\n")
    endforeach()
    foreach(_tu IN ITEMS a b)
      set(_content "${_odr_includes}")
      if(_tu STREQUAL "b")
        string(APPEND _content "int main() { return 0; }\n")
      endif()
      set(_gen ${_selfcontain_dir}/odr_link_${_tu}.cpp)
      set(_existing "")
      if(EXISTS ${_gen})
        file(READ ${_gen} _existing)
      endif()
      if(NOT _existing STREQUAL _content)
        file(WRITE ${_gen} "${_content}")
      endif()
    endforeach()
    add_executable(metl_header_odr_link
                   ${_selfcontain_dir}/odr_link_a.cpp ${_selfcontain_dir}/odr_link_b.cpp)
    target_link_libraries(metl_header_odr_link PRIVATE metl::metl)
    target_compile_features(metl_header_odr_link PRIVATE cxx_std_17)
    set_target_properties(metl_header_odr_link PROPERTIES METL_KIND header_check)
    add_test(
      NAME metl_header_odr_link
      COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR}
              --target metl_header_odr_link --config $<CONFIG>)
    set_tests_properties(metl_header_odr_link PROPERTIES LABELS "metl" TIMEOUT 300 RESOURCE_LOCK metl_cmake_build)

    # (b) Umbrella completeness.
    add_test(
      NAME metl_umbrella_complete
      COMMAND ${CMAKE_COMMAND}
              -D METL_INCLUDE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/include
              -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckUmbrella.cmake)
    set_tests_properties(metl_umbrella_complete PROPERTIES LABELS "metl" TIMEOUT 300)
  endif()

  # -------------------------------------------------------------------------
  # Stack frames at -O2 (GCC and Clang)
  #   The ARM stack probe is built at -Os. GCC copied the CRC nibble tables onto
  #   the stack only at -O2 and -O3, so this TU is built at -O2, with no
  #   sanitizer or coverage flags, and every frame must stay under the 32 bytes
  #   the CRC-16 table would add. See tests/embedded/crc_stack_probe.cpp.
  #   Clang gained -fstack-usage in 13, so older compilers skip these checks.
  # -------------------------------------------------------------------------
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag(-fstack-usage METL_HAVE_FSTACK_USAGE)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC AND METL_HAVE_FSTACK_USAGE)
    add_library(metl_crc_stack_probe OBJECT tests/embedded/crc_stack_probe.cpp)
    target_link_libraries(metl_crc_stack_probe PRIVATE metl::metl)
    target_compile_features(metl_crc_stack_probe PRIVATE cxx_std_17)
    # No LTO: under -flto the object holds IR, and the frames, with their .su
    # file, are only produced at link time, which this object never reaches.
    target_compile_options(metl_crc_stack_probe PRIVATE -O2 -fno-lto -fstack-usage)
    set_target_properties(metl_crc_stack_probe PROPERTIES METL_KIND stack_probe INTERPROCEDURAL_OPTIMIZATION OFF)
    add_test(
      NAME metl_crc_stack_frame
      COMMAND ${CMAKE_COMMAND}
              -D BUILD_DIR=${CMAKE_BINARY_DIR}
              -D TARGET=metl_crc_stack_probe
              -D CONFIG=$<CONFIG>
              -D SU_DIR=${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/metl_crc_stack_probe.dir
              -D MAX_BYTES=31
              -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckStackFrames.cmake)
    set_tests_properties(metl_crc_stack_frame PROPERTIES LABELS "metl" TIMEOUT 300 RESOURCE_LOCK metl_cmake_build)
  endif()
endif()

# ---------------------------------------------------------------------------
# Embedded smoke (freestanding compile check)
# ---------------------------------------------------------------------------
# Builds tests/embedded/embedded_smoke.cpp as a STATIC library so the cross toolchain
# only verifies that every public header instantiates cleanly under freestanding
# ARM (Cortex-M). Intentionally not registered with ctest -- this is a
# compile-only check, never executed. Gated by its own option so it activates
# only with the ARM toolchain (or any other freestanding build the user opts
# into).
if(METL_BUILD_EMBEDDED_SMOKE)
  add_library(metl_embedded_smoke STATIC tests/embedded/embedded_smoke.cpp)
  target_link_libraries(metl_embedded_smoke PRIVATE metl::metl)
  target_compile_features(metl_embedded_smoke PRIVATE cxx_std_17)
  set_target_properties(metl_embedded_smoke PROPERTIES METL_KIND embedded_smoke)
endif()

# ---------------------------------------------------------------------------
# Fuzzers (libFuzzer harnesses — Clang only, opt-in)
# ---------------------------------------------------------------------------
# libFuzzer + -fsanitize=fuzzer is a Clang feature; GCC has no equivalent, so
# the harnesses are only wired up under Clang. A non-clang configure (or the
# default option-off configure) never sees these targets, keeping the default
# host/arm/sanitizer builds untouched.
# ---------------------------------------------------------------------------
# Benchmarks (host only, opt-in)
# ---------------------------------------------------------------------------
# Off by default: they are slow, they are noisy on shared machines, and they are
# not a correctness signal. The `bench-smoke` CI job turns them on, runs them
# with --quick so they cannot rot, and enforces per-benchmark instruction-count
# budgets under cachegrind (tools/check_instructions.py).
if(METL_BUILD_BENCHMARKS)
  if(CMAKE_CROSSCOMPILING)
    message(WARNING "METL_BUILD_BENCHMARKS is ON but this is a cross build; benchmarks are host-only and are skipped.")
  else()
    enable_testing()
    find_package(Threads REQUIRED)
    add_subdirectory(bench)
  endif()
endif()

if(METL_BUILD_FUZZERS)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_subdirectory(fuzz)
  else()
    message(WARNING
            "METL_BUILD_FUZZERS is ON but the compiler is not Clang "
            "(${CMAKE_CXX_COMPILER_ID}); libFuzzer harnesses are skipped.")
  endif()
endif()

# ---------------------------------------------------------------------------
# Examples
# ---------------------------------------------------------------------------
if(METL_BUILD_EXAMPLES)
  # Examples register themselves as CTest smoke tests. enable_testing() is
  # idempotent and safe even when METL_BUILD_TESTS already called it.
  enable_testing()
  add_subdirectory(examples)
endif()

# ---------------------------------------------------------------------------
# Documentation  (Doxygen)
# ---------------------------------------------------------------------------
# `cmake --build build --target metl_docs` generates HTML API docs into
# build/docs/html from the public headers. Optional: only wired up when Doxygen
# is found, so it never blocks a normal build. The CI `docs` job runs it with
# WARN_AS_ERROR so malformed doc comments fail.
option(METL_BUILD_DOCS
       "Add the Doxygen `metl_docs` target when Doxygen is available (default: ON only as the top-level project)"
       ${_metl_is_top_level})
if(METL_BUILD_DOCS)
  find_package(Doxygen QUIET)
  if(DOXYGEN_FOUND)
    set(METL_DOXYGEN_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/docs")
    # API reference is generated from the public headers only. Prose docs
    # (README / COOKBOOK) use GitHub-flavored intra-page anchor links that
    # Doxygen would (correctly) reject as unresolved \ref targets, so they are
    # intentionally not fed to Doxygen.
    set(METL_DOXYGEN_INPUT "${CMAKE_CURRENT_SOURCE_DIR}/include/metl")
    set(METL_DOXYGEN_STRIP "${CMAKE_CURRENT_SOURCE_DIR}/include")
    set(_doxyfile_in "${CMAKE_CURRENT_SOURCE_DIR}/docs/Doxyfile.in")
    set(_doxyfile "${CMAKE_CURRENT_BINARY_DIR}/Doxyfile")
    configure_file(${_doxyfile_in} ${_doxyfile} @ONLY)

    add_custom_target(metl_docs
      COMMAND ${CMAKE_COMMAND} -E make_directory ${METL_DOXYGEN_OUTPUT_DIR}
      COMMAND ${DOXYGEN_EXECUTABLE} ${_doxyfile}
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      COMMENT "Generating METL API documentation with Doxygen"
      VERBATIM)
  else()
    add_custom_target(metl_docs
      COMMAND ${CMAKE_COMMAND} -E echo
              "Doxygen not found — install doxygen to build the API docs."
      COMMAND ${CMAKE_COMMAND} -E false
      COMMENT "Doxygen not available")
  endif()
endif()

# ---------------------------------------------------------------------------
# Install / Export
# ---------------------------------------------------------------------------
if(METL_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)

  install(DIRECTORY include/metl
          DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

  install(TARGETS metl
          EXPORT metlTargets
          INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

  install(EXPORT metlTargets
          FILE metlTargets.cmake
          NAMESPACE metl::
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/metl)

  set(_cfg_in ${CMAKE_CURRENT_SOURCE_DIR}/cmake/metlConfig.cmake.in)
  set(_cfg_out ${CMAKE_CURRENT_BINARY_DIR}/metlConfig.cmake)
  set(_ver_out ${CMAKE_CURRENT_BINARY_DIR}/metlConfigVersion.cmake)

  if(EXISTS ${_cfg_in})
    configure_package_config_file(${_cfg_in} ${_cfg_out}
      INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/metl)
    write_basic_package_version_file(${_ver_out}
      VERSION ${PROJECT_VERSION}
      COMPATIBILITY SameMajorVersion
      ARCH_INDEPENDENT)
    install(FILES ${_cfg_out} ${_ver_out}
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/metl)
  endif()
endif()
