- `METL_ASSERT`, `METL_HARDEN` and `METL_PANIC` are expressions (`cond ? fail() : void()`) instead of
  `do { ... } while (false)` statements, so they can also appear where an expression is needed. Their behaviour, and the code they
  generate on Cortex-M, are unchanged. The reason is coverage: the constant `while (false)` read as an
  untaken branch on every check in lcov exports (#363).
