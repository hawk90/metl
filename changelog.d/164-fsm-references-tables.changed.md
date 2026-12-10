- `fsm` references its transition and hook tables instead of copying them (#164): a `static const`
  table now stays in flash only, and `sizeof(fsm)` drops to the state, two flags and one pointer per
  non-empty table. The tables must outlive the machine; a temporary table no longer compiles (`{}` for
  a zero-length hook table still does). The constructor without hook tables requires both hook
  counts to be 0. The initial state's entry hook never runs: a machine starts in it.
