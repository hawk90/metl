# examples/CMakeLists.txt
#
# Each example is a self-contained main() exercising one or more METL
# modules. Examples link only against metl::metl — they do not pull in
# the test warning/sanitizer options, but we still compile them with
# -Wall -Wextra -Werror below so a warning in an example fails the build.
#
# Every example returns 0 on success and a non-zero code on a broken
# invariant, so each one is also registered with CTest and actually run.

set(_metl_examples
  containers        # fixed_vector + flat_map + ring_buffer
  allocators        # arena_allocator + monotonic_buffer
  handles_and_pools # object_pool vs handle_pool: why a stale handle fails loudly
  shared_packet     # intrusive_ptr over object_pool: several readers, the last one frees
  spsc_isr          # spsc_queue ISR<->main-loop pattern
  shared_events     # guarded<T, irq_lock> + bitset: state an ISR and the main loop both change
  lazy_driver       # once_flag: a driver built on first use, reached from its ISR
  uart_byte_ring    # spsc_byte_ring zero-copy driver region + seam
  mmio_peripheral   # mmio + register_access + bitfield (fake peripheral)
  error_handling    # expected + optional + std::variant (no exceptions)
  assert_handler    # set_assert_handler: safe outputs, a record that survives the reset, safe mode
  callbacks         # function_ref / delegate / fixed_function / event_dispatcher / scope_exit
  log_line          # format.hpp int-to-text + fixed_string, no stdio formatting
  wire_values       # parse.hpp text-to-int: boundary refusal, fixed point, round trip
  coroutine_task    # coro/protothread cooperative tasks
  deadline_tasks    # coro/deadline_scheduler + fixed_priority_queue
  low_power_loop    # deadline_scheduler + tick_extender: sleep until work, and miss none
  tick_extender     # tick_extender: deadlines across a 16-bit timer wrap
  armed_timers      # intrusive_list: a timer in two lists, O(1) cancel
  driver_registry   # intrusive_forward_list: drivers registering across TUs
  blinky_fsm        # fsm + mmio + delegate
  can_frame_parser  # bitfield + crc16 + span + expected
  can_signals       # spsc_queue + bitfield: Intel and Motorola DBC signals
  command_dispatch  # lookup_table + crc32 + endian: binary commands from a host
  sensor_pipeline   # realistic: spsc_queue -> ring_buffer -> fixed_vector
)

# An example spread over several translation units lists the others here, in
# examples/<name>/. examples/<name>.cpp holds main() and is linked first; for
# driver_registry that order is what makes a missing registrar destructor stop
# the program at exit (with its list's translation unit last, it would not).
set(_metl_example_driver_registry_srcs
  driver_registry/uart.cpp
  driver_registry/spi.cpp
)

foreach(_ex IN LISTS _metl_examples)
  metl_cc_binary(
    NAME metl_example_${_ex}
    SRCS ${_ex}.cpp ${_metl_example_${_ex}_srcs}
    DEPS metl::metl
  )

  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(metl_example_${_ex} PRIVATE -Wall -Wextra -Werror)
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    target_compile_options(metl_example_${_ex} PRIVATE /W4 /WX)
  endif()

  add_test(NAME metl_example_${_ex} COMMAND metl_example_${_ex})
  set_tests_properties(metl_example_${_ex} PROPERTIES LABELS "metl;example" TIMEOUT 300)
endforeach()

# Threaded example needs the system thread library on POSIX.
find_package(Threads QUIET)
if(TARGET Threads::Threads)
  target_link_libraries(metl_example_sensor_pipeline PRIVATE Threads::Threads)
endif()
