- `event_dispatcher::subscribe` asserts when the dispatcher is full and returns the `listener_id`
  itself (#155); `try_subscribe` keeps the `optional`. Both assert on an empty listener, which
  `subscribe` used to report as `nullopt`, the same as full (#164). Breaking, loudly: `if (id)`,
  `id.value()`, `*id` and `id.has_value()` on `subscribe`'s result no longer compile. Upgrading from
  1.x: write `try_subscribe` where full is recoverable, keep `subscribe` where it is a bug.
