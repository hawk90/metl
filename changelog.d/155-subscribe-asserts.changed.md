- `event_dispatcher::subscribe` asserts when the dispatcher is full and returns the `listener_id`
  itself (#155); `try_subscribe` keeps the `optional`, and its `nullopt` now means only "full". Both
  assert on an empty listener, which `subscribe` used to report as `nullopt`, the same as full.
  Breaking, loudly: `if (id)`, `id.value()`, `*id` and `id.has_value()` on `subscribe`'s result no
  longer compile. Not caught by the compiler: code that passed a listener that may be empty to
  `try_subscribe`, and took `nullopt` for "nothing subscribed", now stops at the assert; test the
  listener first. Where `METL_ASSERT` is compiled out, `subscribe` on a full dispatcher or with an
  empty listener gives the invalid id and stores nothing. Upgrading from 1.x: write `try_subscribe`
  where full is recoverable, keep `subscribe` where it is a bug.
