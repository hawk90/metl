- `fixed_function` and `fixed_any_invocable` reject a callable larger than `Capacity` at compile time
  (#164). The converting constructors and `operator=` leave overload resolution, as they already did
  for an over-aligned callable, so `std::is_constructible`, `std::is_convertible` and
  `std::is_assignable` answer false; `assign` `static_assert`s with the reason. `try_assign` is
  removed; `fits<F>` answers "does it fit" as a constant. Breaking, loudly: `try_assign` calls no
  longer compile, and neither does converting from a larger-capacity wrapper, even an empty one. The
  error for `f = big{}` is "no viable overloaded '='"; call `assign` to see why. Before, `f = big{}`
  asserted, and at `METL_HARDENING=0` silently kept the old target.
