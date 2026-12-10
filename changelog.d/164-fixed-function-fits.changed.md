- `fixed_function` and `fixed_any_invocable` reject a callable larger than `Capacity` at compile time
  (#164): the converting constructors, `operator=` and `assign` `static_assert`. `try_assign` is
  removed; `fits<F>` answers "does it fit" as a constant. Breaking, loudly: `try_assign` calls no
  longer compile, and neither does converting from a larger-capacity wrapper, even an empty one.
  Before, `f = big{}` asserted, and at `METL_HARDENING=0` silently kept the old target.
