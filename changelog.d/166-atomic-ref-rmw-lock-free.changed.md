- **Breaking (source):** `metl::atomic_ref<T>`'s `exchange`, `compare_exchange_weak`,
  `compare_exchange_strong` and `fetch_*` no longer compile when
  `std::atomic<T>::is_always_lock_free` is false (#166). They used to compile to
  `__atomic_*` library calls, which bare metal lacks or implements with a lock an
  ISR can deadlock against. On ARMv6-M (Cortex-M0/M0+) that is every `T`; on
  ARMv7-M an 8-byte `T`. `load` and `store` are unchanged.
- **Breaking (warning):** `atomic_ref::compare_exchange_weak` and
  `compare_exchange_strong` are `METL_NODISCARD`. A discarded result now warns.
