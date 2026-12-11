- `event_dispatcher::listener_id` is opaque (#164): only the dispatcher makes a valid one, a
  default-constructed id is the invalid id (it was uninitialised), and ids compare with `==` / `!=`.
  Breaking, loudly: `id.value` and `listener_id{n}` no longer compile.
