- `fsm` references its transition and hook tables instead of copying them (#164): a `static const`
  table now stays in flash only, and `sizeof(fsm)` shrinks. On Cortex-M4 (ARM GCC 14, one-byte state
  and event types) `fsm<S, E, 4>` goes from 56 to 12 bytes and `fsm<S, E, 4, 2, 2>` from 100 to 16.
  The tables must outlive the machine. A temporary table no longer compiles (`{}` for a zero-length
  hook table still does), and clang warns about a returned machine that refers to a local table.
  Silent: a table that dies first through a reference passed along, or a table changed after
  construction, compiles as before; the machine now reads the table as it is at each dispatch. The
  constructor without hook tables no longer exists for a machine with hooks: it used to leave the hooks
  empty. The initial state's entry hook never runs: a machine starts in it.
