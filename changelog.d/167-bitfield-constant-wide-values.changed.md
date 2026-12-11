- **Breaking:** `bitfield::insert`, `encode` and `encode_enum` no longer compile when
  they are constant-evaluated (`constexpr`, `constinit`, a template argument) with a
  value wider than the field (#167). `constexpr auto w = bitfield<4, 3>::insert(0, 9);`
  silently wrote field value 1 (word 16). At run time a too-wide value is still masked,
  with no check and no code-size cost, at every hardening level. A namespace-scope
  `const` (not `constexpr`) word with a too-wide initializer still compiles, but is then
  initialized at run time, masked, instead of at compile time; declare register
  constants `constexpr`. New `bitfield::fits(v)` tests a run-time value first.
