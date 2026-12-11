- **Breaking:** `mmio_register`, `mmio_ptr`, `read_once` and `write_once` refuse a `T`
  wider than `std::uintptr_t` (#167). On a 32-bit core a 64-bit `T` or a `double` was
  two bus accesses (`ldrd` on Cortex-M4; two `ldr`, high word first, on Cortex-M0),
  so a latching 64-bit timer tore silently, against the header's one-access promise.
  Access the halves as two word registers.
