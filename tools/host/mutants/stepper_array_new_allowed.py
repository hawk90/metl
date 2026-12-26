"""A mutant for tools/host/check_mutants.py: one behaviour change a named gate must reject."""

MUTANT = {
    "name": "stepper_array_new_allowed",
    "file": "include/metl/coro/stepper.hpp",
    "why": "`new T[n]` of a stepper compiles again in a build without exceptions "
           "and allocates through the global operator new[] (#742). With exceptions "
           "on, the protected operator delete[] still rejects it, so only a "
           "-fno-exceptions build sees this.",
    "kills": "qemu:cortex-m3:control/coro_stepper_test.cpp",
    "old": "  static void* operator new[](std::size_t) = delete;\n",
    "new": "",
}
