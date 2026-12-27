# When a check fails

METL checks its contracts in release builds too. When one is broken, it calls the
assert handler and then `std::abort()`. This page says what the handler of a product
should do. The complete program is
[`examples/assert_handler.cpp`](../examples/assert_handler.cpp).

## Why the default is not enough

On a microcontroller, `abort()` usually hangs:

- In newlib and in picolibc, `abort()` calls `raise(SIGABRT)` and then `_exit()`.
  `_exit()` is yours to write; the one in newlib's `nosys.specs` is an endless loop.
- The semihosting `_exit()` stops at a breakpoint instruction. Without a debugger
  attached that is a HardFault.
- Neither switches interrupts off. Outputs keep their state, and interrupt handlers
  keep running.

So a heater that was on stays on. A watchdog that is fed from a timer interrupt does
not help either, because that interrupt still runs. Feed it from the main loop.

The same happens when your handler returns: METL calls `abort()` after it.

(Read from the machine code of newlib in the Arm GNU Toolchain 14.2 and of picolibc
1.8.10, for Cortex-M3.)

## What the handler does

1. **Notice a second failure.** The handler can fail as well. The second time, only
   reset.
2. **Mask interrupts,** so that none of them switches an output back on. On a part
   with two cores the other core keeps running: stop it too.
3. **Write a record** of the expression, the file and the line, with a count of the
   failures and a CRC.
4. **Put the outputs in a safe state.** After the reset the pins are inputs, so the
   board needs a pull resistor where a floating pin is not safe.
5. **Reset,** with `NVIC_SystemReset()` on a Cortex-M.

Install it with `set_assert_handler` and `set_panic_handler`, first thing in
`main()`, before interrupts are switched on. A check that fails in the constructor of
a global object runs before that and still gets the default.

A HardFault handler can call the same function.

### Rules for the handler

It may run in an interrupt, with a lock held, or with little stack left. So it

- does not wait, not even for a UART: send the report after the restart;
- has no large local variables;
- does not use the object that failed, which may be damaged;
- allocates nothing.

### The record

Put it in a section that the start-up code does not clear, often called `.noinit`.
The linker script must have one.

- After power-on that memory holds random bits. The CRC tells whether the record is
  real, so write it last.
- Copy the text. After a firmware update the pointers mean something else.
- On a core with a data cache, such as the Cortex-M7, clean the cache for the record
  before the reset.

### A device that fails again after each reset

Count the failures in the record. After a few, start in a safe mode: outputs off,
wait for service or an update. Set the count back to zero once the device has run
well for a while.

## Find the place

The file and line name the check inside METL, such as `fixed_vector.hpp:402`. They
do not say which of your vectors it was. With `METL_ASSERT_STRINGS=0` only the line
is left.

The return addresses on the stack say it. Save some words in the handler itself:

```cpp
extern "C" std::uint32_t __stack[];  // from the linker script; often called _estack

const auto* words = static_cast<const std::uint32_t*>(__builtin_frame_address(0));
for (std::size_t i = 0; i < 32 && words + i < __stack; ++i) {
  record.stack[i] = words[i];
}
```

Do not leave out the comparison with the end of the stack. That is often the end of the
RAM as well, and reading past it is a hard fault in the handler itself.

With optimization 16 words were enough in every case we tried; at `-O0` it takes
about 20.

Look up each odd value that lies in flash, minus 1:

```sh
arm-none-eabi-addr2line -Cfie app.elf 0x274
```

One of them is the failed check and the next ones are its callers. With `-i` the tool
also names functions that the compiler inlined. Some values are left over from earlier
calls, so expect a few wrong names.

The return address of the handler alone is not enough. It points into METL's
`assertion_failed`, the same for every check, unless the compiler inlined that
function. [`assert_stack_test.cpp`](../tests/core/assert_stack_test.cpp) runs this on
each Cortex-M in CI.

## Which hardening level

Keep the default, `METL_HARDENING_FAST`, in a product. If the flash is not enough, set
`METL_ASSERT_STRINGS=0` first: every check stays, and only its text goes. Switch the
checks off last.

How much either one saves depends on the types you use, because you pay only for
those. Flash of the common operations of one type (Cortex-M3, Arm GCC 14.2, `-Os`,
printed by `tools/target/check_type_sizes.py --cpu cortex-m3 --variants`):

| Type | Default | Without strings | `NONE` |
|:--|--:|--:|--:|
| `fixed_vector` | 273 B | 179 B | 194 B |
| `ring_buffer` | 321 B | 225 B | 220 B |
| `static_unordered_map` | 525 B | 421 B | 525 B |
| `fixed_string` | 275 B | 195 B | 200 B |
| `optional` | 116 B | 79 B | 36 B |
| `spsc_queue` | 100 B | 100 B | 100 B |
| [14 headers together](../tests/embedded/invariant_probe.cpp) | 4,440 B | 3,848 B | 4,220 B |

- **With a single small type, the checks can cost more than their text.** With the 14
  headers together the text cost more: 592 B against 220 B.
- **A type whose functions report failure by return value has no check to remove,**
  such as `spsc_queue` here. Its size stays the same.
- `METL_HARDENING_DEBUG` is for development: 5,008 B for the 14 headers.
- The strings contain file paths; `-ffile-prefix-map` shortens them.
- **Speed:** of 17 measured operations on a Cortex-M3, 11 take the same number of
  instructions with `NONE` and `FAST`. The others differ by −9 % to +30 %. `DEBUG`
  costs up to 74 % over `FAST`.
- **`NONE` hides mistakes.** For example, `push_back` on a full `fixed_vector` then
  drops the element and says nothing.

## When it is not a broken contract

A queue that is full because a sender was too fast is not a mistake in the program.
Restarting would let anyone who can send data restart the device. Use the `try_`
form there and handle its result:

```cpp
if (!queue.try_push_back(value)) {
  ++dropped;
}
```

The rule: a check is for what your own code promised. Whatever comes from outside is
tested with `try_`. See [the `try_` rule](COOKBOOK.md#the-try_-rule-in-one-paragraph).
