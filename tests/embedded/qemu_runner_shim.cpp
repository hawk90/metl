// Exit reporter for the Cortex-M conformance runner.
//
// Linked into every test with -Wl,--wrap=main, so crt0's call to main lands here
// first. Not every test uses tests/metl_check.hpp and its exit_code(); the others
// return raw status codes. Wrapping main covers all of them and touches no test.
//
// The line this prints is what the runner grades on, rather than QEMU's exit
// status: semihosting SYS_EXIT does not propagate cleanly on every machine +
// libc combination, which is why the existing picolibc smoke job tolerates a
// timeout. A conformance gate cannot tolerate one — a hang and a pass must be
// distinguishable — so the contract is explicit:
//
//   METL_QEMU_EXIT 0     the test's main returned 0
//   METL_QEMU_EXIT <n>   it returned n
//   (no line at all)     it hung, crashed, or never reached the end
//
// The absence of the line is a failure, so an early abort cannot be mistaken for
// a pass no matter what it printed on the way out.

#include "vectors.hpp"

#include <cstdio>

#if defined(__ARM_ARCH_6M__)
// The vector table of an ARMv6-M build, in place of picolibc's: see vectors.hpp.
extern "C" {
extern std::uint32_t __stack[];
void _start();
void arm_hardfault_isr();

static void unexpected() {
  std::printf("an interrupt without a handler\n");
  for (;;) {
  }
}

void (*volatile metl_test_vectors[metl_test::vector_count])() = {};

static void through_the_table() {
  std::uint32_t number = 0;
  __asm__ __volatile__("mrs %0, ipsr" : "=r"(number));
  void (*const handler)() = metl_test_vectors[number & 0x3Fu];
  if (handler != nullptr) {
    handler();
  } else if (number == 3) {
    arm_hardfault_isr();
  } else {
    unexpected();
  }
}

union vector {
  const void* stack;
  void (*handler)();
};

#define METL_VECTOR_4                                                                                  \
  {.handler = &through_the_table}, {.handler = &through_the_table}, {.handler = &through_the_table}, { \
    .handler = &through_the_table                                                                      \
  }
__attribute__((used, section(".data.init.enter"))) extern const vector __interrupt_vector[];
const vector __interrupt_vector[metl_test::vector_count] = {{.stack = __stack},
                                                            {.handler = &_start},
                                                            {.handler = &through_the_table},
                                                            {.handler = &through_the_table},
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4,
                                                            METL_VECTOR_4};
}
#endif

extern "C" int __real_main(void);

extern "C" int __wrap_main(int argc, char** argv) {
  (void)argc;
  (void)argv;

  std::printf("METL_QEMU_BEGIN\n");
  const int status = __real_main();
  std::printf("METL_QEMU_EXIT %d\n", status);
  std::fflush(stdout);
  return status;
}

// A program may also end here, as examples/assert_handler.cpp does. abort() does not.
extern "C" [[noreturn]] void __real__Exit(int status);

extern "C" [[noreturn]] void __wrap__Exit(int status) {
  std::printf("METL_QEMU_EXIT %d\n", status);
  std::fflush(stdout);
  __real__Exit(status);
}
